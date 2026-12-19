"""The plugin in a host (pedalboard, JUCE): it plays the score it keeps in its state, with MuseScore's SoundFont,
and it talks to MuseScore's DAW mode (here a stand-in, fake_musescore.py).

    SCOREBRIDGE_PLUGIN=<ScoreBridge.vst3> SCOREBRIDGE_SOUNDFONT=<MS Basic.sf3> pytest tests
"""
import io
import os
import struct
import subprocess
import sys
import time
from pathlib import Path

import mido
import numpy as np
import pedalboard
import pytest

sys.path.insert(0, str(Path(__file__).parent))
import juce_state  # noqa: E402

os.environ.setdefault("SCOREBRIDGE_FREE_RUN", "1")   # pedalboard has no transport of its own
PLUGIN = os.environ.get("SCOREBRIDGE_PLUGIN", "")
SOUNDFONT = os.environ.get("SCOREBRIDGE_SOUNDFONT", "")
RATE = 44100

pytestmark = pytest.mark.skipif(not PLUGIN, reason="SCOREBRIDGE_PLUGIN not set")


def score_midi(notes, bpm=120, program=0, channel=0, port=None):
    """notes: (beat, length in beats, key); MuseScore's division (480)"""
    f = mido.MidiFile(ticks_per_beat=480)
    conductor = mido.MidiTrack([mido.MetaMessage("set_tempo", tempo=mido.bpm2tempo(bpm))])
    part = mido.MidiTrack()
    if port is not None:
        part.append(mido.MetaMessage("midi_port", port=port))
    part.append(mido.Message("program_change", program=program, channel=channel))
    events = []
    for beat, length, key in notes:
        events.append((int(beat * 480), 1, key))
        events.append((int((beat + length) * 480), 0, key))
    now = 0
    for tick, on, key in sorted(events):
        part.append(mido.Message("note_on" if on else "note_off", note=key, velocity=100 if on else 0,
                                 channel=channel, time=tick - now))
        now = tick
    f.tracks += [conductor, part]
    buf = io.BytesIO()
    f.save(file=buf)
    return buf.getvalue()


DEFAULT_PARAMS = (0.769, 1.0, 1.0, 0.5, 0.0, 0.0, 1.0)


def load(midi=b"", mscz=b"", soundfont=SOUNDFONT, params=DEFAULT_PARAMS, sync_id=None):
    p = pedalboard.load_plugin(PLUGIN)
    state = juce_state.plugin_state(list(params), soundfont.encode(), mscz, midi, sync_id)
    p.raw_state = juce_state.with_component_state(p.raw_state, state)
    return p


def render(p, seconds, midi_in=()):
    """The SoundFont loads on a worker thread (seconds, the first time in a process): played notes tell when it is
    there. Then the real render, from a reset (all sounds off, the clock back at 0)."""
    probe = [(mido.Message("note_on", channel=15, note=60, velocity=100).bytes(), 0.0),
             (mido.Message("note_off", channel=15, note=60).bytes(), 0.1)]
    deadline = time.time() + 90
    while time.time() < deadline:
        out = p.process(probe, 0.2, RATE, num_channels=2, buffer_size=512, reset=True)
        if loudness(out, 0, 0.2) > 1e-3:
            break
        time.sleep(0.3)
    else:
        raise AssertionError("the SoundFont did not load")
    p.process([], 4.0, RATE, num_channels=2, buffer_size=512, reset=False)   # the probe's reverb dies away
    return p.process(list(midi_in), seconds, RATE, num_channels=2, buffer_size=512, reset=True)


def loudness(audio, start, end):
    a = audio[:, int(start * RATE):int(end * RATE)]
    return float(np.sqrt(np.mean(a ** 2))) if a.size else 0.0


def test_is_an_instrument():
    p = pedalboard.load_plugin(PLUGIN)
    assert p.is_instrument
    assert p.name == "ScoreBridge"
    assert {"volume_db", "sound", "midi_out", "transpose_st", "sync_id", "source", "tempo_to_daw"} <= set(p.parameters)


def test_state_round_trip():
    midi = score_midi([(0, 1, 60)])
    p = load(midi=midi, mscz=b"PK fake mscz")
    st = juce_state.component_state(p.raw_state)
    magic, version, n = struct.unpack("<iii", st[:12])
    assert magic == 0x31524253 and version == 2 and n == 7
    assert midi in st
    assert b"PK fake mscz" in st


@pytest.mark.skipif(not SOUNDFONT, reason="SCOREBRIDGE_SOUNDFONT not set")
def test_plays_the_score_on_time():
    # 120 BPM: a note at beats 2 and 6 (1 s and 3 s), half a beat long; silence between
    p = load(midi=score_midi([(2, 0.5, 60), (6, 0.5, 67)]))
    # pedalboard gives no transport: the plugin runs its own clock with the score's tempo
    out = render(p, 5.0)
    assert loudness(out, 0.0, 0.9) < 1e-4, "sound before the first note"
    assert loudness(out, 1.02, 1.3) > 1e-3, "no first note at 1 s"
    assert loudness(out, 2.4, 2.9) < loudness(out, 1.02, 1.3) / 10, "the first note did not end"
    assert loudness(out, 3.02, 3.3) > 1e-3, "no second note at 3 s"


@pytest.mark.skipif(not SOUNDFONT, reason="SCOREBRIDGE_SOUNDFONT not set")
def test_sound_off_and_live_input():
    p = load(midi=score_midi([(0, 4, 60)]))
    render(p, 0.1)
    p.sound = False
    out = p.process([], 1.0, RATE, num_channels=2, buffer_size=512, reset=True)
    assert loudness(out, 0, 1.0) == 0.0, "Sound off still sounds"
    p = load(midi=b"")
    live = [mido.Message("note_on", note=64, velocity=100, time=0.2), mido.Message("note_off", note=64, time=0.6)]
    out = render(p, 1.0, [(m.bytes(), m.time) for m in live])
    assert loudness(out, 0.0, 0.15) < 1e-4 and loudness(out, 0.25, 0.5) > 1e-3


@pytest.mark.skipif(not SOUNDFONT, reason="SCOREBRIDGE_SOUNDFONT not set")
def test_more_than_16_channels():
    # MuseScore puts further instruments on port 1: they play too
    p = load(midi=score_midi([(2, 0.5, 72)], channel=3, port=1))
    out = render(p, 2.0)
    assert loudness(out, 1.02, 1.3) > 1e-3


def test_bad_midi_is_refused():
    p = load(midi=b"not midi at all")
    # the state with unreadable MIDI keeps the plugin working (no score)
    out = p.process([], 0.2, RATE, num_channels=2, buffer_size=512, reset=True)
    assert out.shape[0] == 2


def test_talks_to_musescore(tmp_path):
    """The DAW mode's side of the protocol, played by fake_musescore.py: the plugin starts it with the score,
    it answers hello and sends a new score and its MIDI, which the plugin keeps and plays."""
    log = tmp_path / "fake.log"
    env = dict(os.environ, SCOREBRIDGE_AUTOSTART="1", SCOREBRIDGE_MUSESCORE=str(Path(__file__).parent / "fake_musescore.py"),
               FAKE_MUSESCORE_LOG=str(log), FAKE_MUSESCORE_PYTHON=sys.executable)
    code = f"""
import sys, time
sys.path.insert(0, {str(Path(__file__).parent)!r})
import juce_state, pedalboard
p = pedalboard.load_plugin({PLUGIN!r})
p.raw_state = juce_state.with_component_state(p.raw_state, juce_state.plugin_state([0.769, 1, 1, 0.5, 0, 0, 1], b"", b"OLD MSCZ", b""))
# the controller gets its link to the processor when the host connects them: give MuseScore time to answer
for _ in range(100):
    time.sleep(0.1)
    st = juce_state.component_state(p.raw_state)
    if b"NEW MSCZ" in st:
        break
st = juce_state.component_state(p.raw_state)
print("NEW" if b"NEW MSCZ" in st else "OLD", "MIDI" if b"MThd" in st else "NOMIDI")
"""
    r = subprocess.run([sys.executable, "-c", code], env=env, capture_output=True, text=True, timeout=120)
    text = log.read_text() if log.exists() else ""
    assert "NEW MIDI" in r.stdout, (r.stdout, r.stderr, text)
    assert "file-content=OLD MSCZ" in text, text   # the plugin gave MuseScore the score it had
    assert "show embed=0" in text, text


def sync_files(tmp_path, sync_id):
    d = tmp_path / "sync"
    return d / f"{sync_id}.sb", d / f"{sync_id}.mid"


def test_writes_the_score_for_the_daw_scripts(tmp_path, monkeypatch):
    """What the Reaper and Ableton scripts read (sync.h): tempi, time signatures and notes in quarter notes,
    under the plugin's Sync ID, which it keeps in its state and shows as a parameter"""
    monkeypatch.setenv("SCOREBRIDGE_CONFIG_DIR", str(tmp_path))
    f = mido.MidiFile(ticks_per_beat=480)
    conductor = mido.MidiTrack([mido.MetaMessage("set_tempo", tempo=mido.bpm2tempo(90)),
                                mido.MetaMessage("time_signature", numerator=3, denominator=4),
                                mido.MetaMessage("time_signature", numerator=6, denominator=8, time=1440),
                                mido.MetaMessage("set_tempo", tempo=mido.bpm2tempo(140), time=0)])
    part = mido.MidiTrack([mido.Message("program_change", program=40, channel=2),
                           mido.Message("note_on", note=67, velocity=80, channel=2, time=480),
                           mido.Message("note_off", note=67, channel=2, time=240)])
    f.tracks += [conductor, part]
    buf = io.BytesIO()
    f.save(file=buf)
    midi = buf.getvalue()

    p = load(midi=midi, sync_id=123456)
    assert abs(p.parameters["sync_id"].raw_value * 2 ** 20 - 123456) < 0.5
    sb, mid = sync_files(tmp_path, 123456)
    assert mid.read_bytes() == midi
    text = sb.read_text()
    assert "id 123456\n" in text
    assert "tempo 0.000000 90.000\n" in text and "tempo 3.000000 140.000\n" in text
    assert "timesig 0.000000 3 4\n" in text and "timesig 3.000000 6 8\n" in text
    assert "note 1.000000 0.500000 2 67 80\n" in text
    assert "program 0.000000 2 40\n" in text
    # The id goes with the plugin's state
    st = juce_state.component_state(p.raw_state)
    assert struct.unpack("<i", st[-4:])[0] == 123456


def test_a_new_plugin_has_its_own_id(tmp_path, monkeypatch):
    monkeypatch.setenv("SCOREBRIDGE_CONFIG_DIR", str(tmp_path))
    a = pedalboard.load_plugin(PLUGIN).parameters["sync_id"].raw_value
    b = pedalboard.load_plugin(PLUGIN).parameters["sync_id"].raw_value
    assert a > 0 and b > 0 and a != b


@pytest.mark.skipif(not SOUNDFONT, reason="SCOREBRIDGE_SOUNDFONT not set")
def test_track_midi_source():
    """Source = Track MIDI: the score's notes are not played by the plugin (the DAW's clip has them); the clip's
    notes sound, with the instrument of the score's note they match"""
    score = score_midi([(2, 0.5, 72)], program=73, channel=3)   # a flute on channel 4
    params = list(DEFAULT_PARAMS)
    params[5] = 1.0
    p = load(midi=score, params=params)
    out = render(p, 2.0)
    assert loudness(out, 1.02, 1.3) < 1e-4, "the plugin still plays the score itself"
    clip = [(mido.Message("note_on", note=72, velocity=100).bytes(), 1.0),
            (mido.Message("note_off", note=72).bytes(), 1.25)]
    out = p.process(clip, 2.0, RATE, num_channels=2, buffer_size=512, reset=True)
    assert loudness(out, 1.02, 1.3) > 1e-3, "the track's note does not sound"
