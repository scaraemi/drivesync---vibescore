"""The DAW scripts (daw/) read what the plugin really writes; their own tests run here too."""
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

DAW = Path(__file__).parent.parent / "daw"
sys.path.insert(0, str(DAW / "ableton" / "ScoreBridge"))   # sync_core alone: no Live needed
sys.path.insert(0, str(Path(__file__).parent))


def test_reaper_script():
    lua = shutil.which("lua5.4") or shutil.which("lua")
    if not lua:
        pytest.skip("no Lua")
    r = subprocess.run([lua, "test_reaper_sync.lua"], cwd=DAW / "reaper", capture_output=True, text=True)
    assert r.returncode == 0 and "all passed" in r.stdout, r.stdout + r.stderr


def test_ableton_script():
    r = subprocess.run([sys.executable, "-m", "pytest", "-q", "-p", "no:cacheprovider", "."], cwd=DAW / "ableton",
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stdout + r.stderr


@pytest.mark.skipif(not os.environ.get("SCOREBRIDGE_PLUGIN"), reason="SCOREBRIDGE_PLUGIN not set")
def test_scripts_read_what_the_plugin_writes(tmp_path, monkeypatch):
    import juce_state
    import pedalboard
    from test_scorebridge import DEFAULT_PARAMS, score_midi
    import sync_core

    monkeypatch.setenv("SCOREBRIDGE_CONFIG_DIR", str(tmp_path))
    p = pedalboard.load_plugin(os.environ["SCOREBRIDGE_PLUGIN"])
    state = juce_state.plugin_state(list(DEFAULT_PARAMS), b"", b"", score_midi([(2, 0.5, 60), (6, 1, 67)], bpm=100), 4242)
    p.raw_state = juce_state.with_component_state(p.raw_state, state)
    s = sync_core.read_score(4242)
    assert s and s["id"] == 4242
    assert s["tempos"] == [(0.0, 100.0)]
    assert [(q, length, k) for q, length, _, k, _ in s["notes"]] == [(2.0, 0.5, 60), (6.0, 1.0, 67)]
