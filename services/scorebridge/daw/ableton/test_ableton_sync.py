"""Tests of the Ableton Live Remote Script against a stand-in of the parts of Live's object model it uses.
    pytest daw/ableton
"""
import sys
import types
from pathlib import Path

import pytest

# Live's control surface framework, as far as the script uses it
_framework = types.ModuleType("_Framework")
_cs = types.ModuleType("_Framework.ControlSurface")


class ControlSurface:
    def __init__(self, c_instance):
        self.logged = []

    def log_message(self, msg):
        self.logged.append(msg)

    def song(self):
        return self._song

    def update_display(self):
        pass

    def disconnect(self):
        pass


_cs.ControlSurface = ControlSurface
sys.modules.setdefault("_Framework", _framework)
sys.modules.setdefault("_Framework.ControlSurface", _cs)

sys.path.insert(0, str(Path(__file__).parent))
import ScoreBridge  # noqa: E402
from ScoreBridge import sync_core  # noqa: E402

SCORE = ("scorebridge 1\nid 777\nhash aaaa\nname Violino\ndivision 480\nend 9.000000\n"
         "tempo 0.000000 90.000\ntempo 3.000000 140.000\ntimesig 0.000000 3 4\ntimesig 3.000000 6 8\n"
         "program 0.000000 2 40\nnote 1.000000 0.500000 2 67 80\nnote 4.500000 1.500000 2 69 90\n")


class Param:
    def __init__(self, name, value, max=1.0):
        self.name, self.value, self.min, self.max = name, value, 0.0, max


class Device:
    def __init__(self, sync_id, tempo=1.0, show_params=True):
        self.name = "ScoreBridge"
        self.class_display_name = "ScoreBridge"
        self.parameters = [Param("Device On", 1.0), Param("Volume", 0.77)]
        if show_params:
            self.parameters += [Param("Sync ID", sync_id / 2 ** 20), Param("Source", 0.0), Param("Tempo to DAW", tempo)]


class Clip:
    def __init__(self, length, start=0.0):
        self.length, self.start_time, self.name = length, start, ""
        self.notes, self.signature_numerator, self.signature_denominator = [], 4, 4

    def add_new_notes(self, specs):
        self.notes += list(specs)

    def set_notes(self, notes):   # Live 10's way: (pitch, start, duration, velocity, mute)
        self.notes += list(notes)


class Track:
    def __init__(self, name, devices, new_api=True):
        self.name, self.devices, self.arrangement_clips = name, devices, []
        if new_api:
            self.create_midi_clip = self._create

    def _create(self, start, length):
        c = Clip(length, start)
        self.arrangement_clips.append(c)
        return c

    def delete_clip(self, clip):
        self.arrangement_clips.remove(clip)


class Song:
    def __init__(self, tracks):
        self.tracks, self.tempo, self.current_song_time = tracks, 120.0, 0.0
        self.signature_numerator, self.signature_denominator = 4, 4


class Spec:
    def __init__(self, **kw):
        self.__dict__.update(kw)


FakeLive = types.SimpleNamespace(Clip=types.SimpleNamespace(MidiNoteSpecification=Spec))


@pytest.fixture
def config(tmp_path, monkeypatch):
    monkeypatch.setenv("SCOREBRIDGE_CONFIG_DIR", str(tmp_path))
    (tmp_path / "sync").mkdir()
    return tmp_path


def write(config, text=SCORE, sid=777):
    (config / "sync" / f"{sid}.sb").write_text(text)


def test_clip_tempo_and_time_signature(config):
    write(config)
    device = Device(777)
    track = Track("Violino", [device])
    song = Song([track])
    sync = sync_core.Sync(lambda: song, FakeLive)
    sync.poll(now=100)

    assert len(track.arrangement_clips) == 1
    clip = track.arrangement_clips[0]
    assert clip.name == "ScoreBridge: Violino" and clip.start_time == 0 and clip.length == 9
    assert [(n.pitch, n.start_time, n.duration, n.velocity) for n in clip.notes] == [(67, 1.0, 0.5, 80), (69, 4.5, 1.5, 90)]
    assert (clip.signature_numerator, clip.signature_denominator) == (3, 4)
    assert device.parameters[3].value == 1.0, "Source set to Track MIDI"
    assert (song.signature_numerator, song.signature_denominator) == (3, 4)
    assert song.tempo == 90.0

    # The tempo follows the song's position
    song.current_song_time = 3.5
    sync.poll(now=100.1)
    assert song.tempo == 140.0

    # Unchanged: nothing rewritten
    clip.notes.append("user")
    sync.poll(now=101)
    assert track.arrangement_clips[0] is clip

    # Changed: replaced, not added; a clip of the user stays
    user = Clip(4, 16.0)
    user.name = "mine"
    track.arrangement_clips.append(user)
    write(config, SCORE.replace("hash aaaa", "hash bbbb"))
    sync.poll(now=102)
    assert len(track.arrangement_clips) == 2 and user in track.arrangement_clips


def test_tempo_to_daw_off(config):
    write(config)
    song = Song([Track("Violino", [Device(777, tempo=0.0)])])
    sync_core.Sync(lambda: song, FakeLive).poll(now=100)
    assert song.tempo == 120.0 and song.signature_numerator == 4
    assert len(song.tracks[0].arrangement_clips) == 1


def test_parameters_not_shown_by_live(config):
    # Live may not list a plugin's parameters: the track's name, or the only score, tells which file
    write(config)
    track = Track("Violino", [Device(0, show_params=False)])
    song = Song([track])
    sync_core.Sync(lambda: song, FakeLive).poll(now=100)
    assert len(track.arrangement_clips) == 1


def test_older_live_through_a_session_slot(config):
    write(config)

    class Slot:
        def __init__(self):
            self.has_clip, self.clip = False, None

        def create_clip(self, length):
            self.clip, self.has_clip = Clip(length), True

        def delete_clip(self):
            self.clip, self.has_clip = None, False

    track = Track("Violino", [Device(777)], new_api=False)
    track.clip_slots = [Slot(), Slot()]

    def duplicate(clip, time):
        copy = Clip(clip.length, time)
        copy.name, copy.notes = clip.name, list(clip.notes)
        track.arrangement_clips.append(copy)

    track.duplicate_clip_to_arrangement = duplicate
    song = Song([track])
    sync_core.Sync(lambda: song, FakeLive).poll(now=100)
    assert len(track.arrangement_clips) == 1 and len(track.arrangement_clips[0].notes) == 2
    assert not track.clip_slots[0].has_clip, "the Session slot is left empty"


def test_incomplete_file_is_ignored(config):
    write(config, SCORE[:30])
    track = Track("Violino", [Device(777)])
    sync_core.Sync(lambda: Song([track]), FakeLive).poll(now=100)
    assert track.arrangement_clips == []


def test_control_surface(config):
    write(config)
    track = Track("Violino", [Device(777)])
    song = Song([track])
    surface = ScoreBridge.create_instance(None)
    surface._song = song
    surface.update_display()
    assert len(track.arrangement_clips) == 1
    assert track.arrangement_clips[0].notes[0] == (67, 1.0, 0.5, 80, False)
    surface.disconnect()
