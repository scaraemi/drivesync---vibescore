"""The state of a VST3 plugin as JUCE (pedalboard) keeps it: b'VC2!' + size + XML with the component's state in
JUCE's own base64 (MemoryBlock::toBase64Encoding). Lets the tests give the plugin a score as a DAW would."""
import re
import struct

_TABLE = ".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+"


def _encode(data: bytes) -> str:
    bits = int.from_bytes(data, "little")
    n = (len(data) * 8 + 5) // 6
    return f"{len(data)}." + "".join(_TABLE[(bits >> (6 * i)) & 63] for i in range(n))


def _decode(text: str) -> bytes:
    size, _, chars = text.partition(".")
    bits = 0
    for i, c in enumerate(chars):
        bits |= _TABLE.index(c) << (6 * i)
    return (bits & ((1 << (int(size) * 8)) - 1)).to_bytes(int(size), "little")


def component_state(raw: bytes) -> bytes:
    xml = raw[8:].rstrip(b"\0").decode()
    return _decode(re.search(r"<IComponent>(.*?)</IComponent>", xml).group(1))


def with_component_state(raw: bytes, state: bytes) -> bytes:
    xml = raw[8:].rstrip(b"\0").decode()
    xml = re.sub(r"<IComponent>.*?</IComponent>", f"<IComponent>{_encode(state)}</IComponent>", xml)
    body = xml.encode()
    return b"VC2!" + struct.pack("<I", len(body)) + body + b"\0"


def plugin_state(params, soundfont=b"", mscz=b"", midi=b"", sync_id=None):
    """The plugin's own format (processor.cpp): 'SBR1', version, parameters, SoundFont, .mscz, MIDI, Sync ID (2)"""
    version = 1 if sync_id is None else 2
    out = struct.pack("<iii", 0x31524253, version, len(params)) + b"".join(struct.pack("<d", v) for v in params)
    for blob in (soundfont, mscz, midi):
        out += struct.pack("<i", len(blob)) + blob
    if sync_id is not None:
        out += struct.pack("<i", sync_id)
    return out
