# SPDX-License-Identifier: GPL-3.0-only
#
# DAW mode: MuseScore as the score editor of the ScoreBridge VST3 plugin (services/scorebridge). Started by the
# plugin with SCOREBRIDGE_* in its environment; without them, it only records where this app and its sounds are,
# so the plugin can find them.

muse_create_module(dawbridge NO_UNITY)

target_sources(dawbridge PRIVATE
    dawbridgemodule.cpp
    dawbridgemodule.h

    internal/dawbridgeservice.cpp
    internal/dawbridgeservice.h
)

target_link_libraries(dawbridge PRIVATE Qt::Network)
if (TARGET iex_midi)
    # The plugin plays the score's MIDI export (repeats unrolled)
    target_link_libraries(dawbridge PRIVATE iex_midi)
    target_compile_definitions(dawbridge PRIVATE DAWBRIDGE_HAS_MIDI)
endif()
