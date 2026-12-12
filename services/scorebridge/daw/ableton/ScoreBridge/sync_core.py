# ScoreBridge for Ableton Live: the work, without Live's control surface framework (testable outside Live).
# Python 3.7+ (Live 11 has 3.7). See __init__.py for what it does.

import os
import sys
import time

SYNC_ID_RANGE = 1 << 20
CLIP_PREFIX = "ScoreBridge"


def config_dir():
    over = os.environ.get("SCOREBRIDGE_CONFIG_DIR")
    if over:
        return over
    if sys.platform.startswith("win"):
        return os.path.join(os.environ.get("APPDATA", ""), "ScoreBridge")
    if sys.platform == "darwin":
        return os.path.join(os.path.expanduser("~"), "Library", "Application Support", "ScoreBridge")
    base = os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    return os.path.join(base, "ScoreBridge")


def sync_dir():
    return os.path.join(config_dir(), "sync")


def parse(text):
    """The score as the plugin writes it (services/scorebridge/plugin/source/sync.h); None if not complete"""
    if not text or not text.startswith("scorebridge 1\n"):
        return None
    s = {"hash": None, "id": 0, "name": "", "end": 0.0, "tempos": [], "timesigs": [], "notes": []}
    for line in text.split("\n"):
        kind, _, rest = line.partition(" ")
        f = rest.split(" ")
        try:
            if kind == "hash":
                s["hash"] = rest
            elif kind == "id":
                s["id"] = int(rest)
            elif kind == "name":
                s["name"] = rest
            elif kind == "end":
                s["end"] = float(rest)
            elif kind == "tempo":
                s["tempos"].append((float(f[0]), float(f[1])))
            elif kind == "timesig":
                s["timesigs"].append((float(f[0]), int(f[1]), int(f[2])))
            elif kind == "note":
                s["notes"].append((float(f[0]), float(f[1]), int(f[2]), int(f[3]), int(f[4])))
        except (ValueError, IndexError):
            return None
    if not s["hash"] or not s["tempos"]:
        return None
    s["tempos"].sort()
    s["timesigs"].sort()
    return s


def read_score(sync_id):
    try:
        with open(os.path.join(sync_dir(), "%d.sb" % sync_id), "r", encoding="utf-8") as f:
            return parse(f.read())
    except (OSError, UnicodeDecodeError):
        return None


def tempo_at(score, q):
    bpm = score["tempos"][0][1]
    for at, value in score["tempos"]:
        if at <= q + 1e-9:
            bpm = value
        else:
            break
    return bpm


def param(device, name):
    for p in device.parameters:
        if p.name == name:
            return p
    return None


def instances(song):
    """Every ScoreBridge in the set, in track order: dicts with track, device, id (0 if unknown), tempo (bool)"""
    found = []
    for track in song.tracks:
        for device in track.devices:
            if CLIP_PREFIX not in (device.name or "") and CLIP_PREFIX not in getattr(device, "class_display_name", ""):
                continue
            sync = param(device, "Sync ID")
            tempo = param(device, "Tempo to DAW")
            sid = int(round(sync.value * SYNC_ID_RANGE)) if sync is not None else 0
            found.append({"track": track, "device": device, "id": sid,
                          "tempo": tempo is None or tempo.value >= 0.5})
    return found


def resolve_ids(found):
    """Plugins whose Sync ID Live does not show (parameters not configured): by the track's name, or the only one"""
    missing = [i for i in found if i["id"] <= 0]
    if not missing:
        return
    try:
        names = [n for n in os.listdir(sync_dir()) if n.endswith(".sb")]
    except OSError:
        return
    scores = {}
    for n in names:
        s = read_score(int(n[:-3])) if n[:-3].isdigit() else None
        if s:
            scores[s["id"]] = s
    taken = set(i["id"] for i in found if i["id"] > 0)
    for inst in missing:
        for sid, s in scores.items():
            if sid not in taken and s["name"] and s["name"] == inst["track"].name:
                inst["id"] = sid
                taken.add(sid)
                break
    still = [i for i in found if i["id"] <= 0]
    free = [sid for sid in scores if sid not in taken]
    if len(still) == 1 and len(free) == 1:
        still[0]["id"] = free[0]


def remove_our_clips(track):
    for clip in list(getattr(track, "arrangement_clips", [])):
        if (clip.name or "").startswith(CLIP_PREFIX):
            track.delete_clip(clip)


def note_specs(Live, notes):
    if Live is not None and hasattr(getattr(Live, "Clip", None), "MidiNoteSpecification"):
        return [Live.Clip.MidiNoteSpecification(pitch=k, start_time=q, duration=max(length, 1e-3), velocity=v, mute=False)
                for q, length, _, k, v in notes], True
    return [(k, q, max(length, 1e-3), v, False) for q, length, _, k, v in notes], False


def write_clip(Live, song, track, score):
    """The score's notes in a clip from the start of the Arrangement, replacing the previous one. Clips have no MIDI
    channels: the plugin gives each note the instrument of the score's note it matches."""
    remove_our_clips(track)
    length = max(score["end"], 1.0)
    if hasattr(track, "create_midi_clip"):   # Live 12.1.10 and later
        clip = track.create_midi_clip(0.0, length)
        slot = None
    else:   # through an empty Session slot
        slot = next((s for s in track.clip_slots if not s.has_clip), None)
        if slot is None:
            song.create_scene(-1)
            slot = track.clip_slots[len(track.clip_slots) - 1]
        slot.create_clip(length)
        clip = slot.clip
    name = CLIP_PREFIX + (": " + score["name"] if score["name"] else "")
    clip.name = name
    if score["timesigs"]:
        clip.signature_numerator = score["timesigs"][0][1]
        clip.signature_denominator = score["timesigs"][0][2]
    specs, extended = note_specs(Live, score["notes"])
    if specs:
        if extended:
            clip.add_new_notes(tuple(specs))
        else:
            clip.set_notes(tuple(specs))
    if slot is not None:
        track.duplicate_clip_to_arrangement(clip, 0.0)
        slot.delete_clip()
        for c in track.arrangement_clips:
            if abs(c.start_time) < 1e-6 and not (c.name or "").startswith(CLIP_PREFIX):
                c.name = name
    return True


class Sync(object):
    """Polled by the control surface every ~100 ms"""

    def __init__(self, song_getter, Live=None, log=None):
        self.song = song_getter
        self.Live = Live
        self.log = log or (lambda msg: None)
        self.applied = {}       # (track name, id) -> hash
        self.tempo_score = None
        self.last_poll = 0.0

    def poll(self, now=None):
        now = time.time() if now is None else now
        song = self.song()
        if now - self.last_poll >= 0.5:
            self.last_poll = now
            self.check_scores(song)
        self.follow_tempo(song)

    def check_scores(self, song):
        found = instances(song)
        resolve_ids(found)
        tempo_set = False
        for inst in found:
            if inst["id"] <= 0:
                continue
            score = read_score(inst["id"])
            if score is None:
                continue
            key = (inst["track"].name, inst["id"])
            if self.applied.get(key) != score["hash"]:
                try:
                    write_clip(self.Live, song, inst["track"], score)
                    source = param(inst["device"], "Source")
                    if source is not None:
                        source.value = source.max if hasattr(source, "max") else 1.0
                    self.applied[key] = score["hash"]
                    self.log("ScoreBridge: clip of %s written" % inst["track"].name)
                except Exception as e:   # noqa: BLE001 - one plugin's failure must not stop the others
                    self.log("ScoreBridge: %s" % e)
            if inst["tempo"] and not tempo_set:
                tempo_set = True
                if self.tempo_score is None or self.tempo_score["hash"] != score["hash"]:
                    self.tempo_score = score
                    if score["timesigs"]:
                        song.signature_numerator = score["timesigs"][0][1]
                        song.signature_denominator = score["timesigs"][0][2]
        if not tempo_set:
            self.tempo_score = None

    def follow_tempo(self, song):
        """Live lets scripts set the tempo, not write it in the Arrangement: it is set as the song plays (and
        where it stands when stopped), from the score's tempo map"""
        score = self.tempo_score
        if score is None:
            return
        bpm = min(max(tempo_at(score, song.current_song_time), 20.0), 999.0)
        if abs(song.tempo - bpm) > 0.005:
            song.tempo = bpm
