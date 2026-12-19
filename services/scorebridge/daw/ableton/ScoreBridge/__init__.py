# ScoreBridge for Ableton Live (a Remote Script: no Max for Live needed).
#
# A VST3 plugin cannot put a clip on its track nor change Live's tempo: the ScoreBridge plugin writes the score
# (<config>/ScoreBridge/sync/<Sync ID>.sb) and this script, chosen as a Control Surface, does the rest:
#   * on the plugin's track, an Arrangement clip "ScoreBridge" from the start with the score's notes, replaced at
#     every change in MuseScore; the plugin's "Source" set to "Track MIDI", so it plays that clip;
#   * the set's time signature from the score's first one, and the tempo of the score where the song is, set as it
#     plays (Live does not let scripts write tempo automation in the Arrangement).
#
# Install: copy this "ScoreBridge" folder to the User Library's "Remote Scripts" folder
# (Windows: Documents\Ableton\User Library\Remote Scripts; macOS: ~/Music/Ableton/User Library/Remote Scripts),
# restart Live, then Settings > Link, Tempo & MIDI > Control Surface: ScoreBridge (no input, no output).

from __future__ import absolute_import

try:
    import Live
except ImportError:   # outside Live (tests)
    Live = None

from _Framework.ControlSurface import ControlSurface

from .sync_core import Sync


class ScoreBridge(ControlSurface):
    def __init__(self, c_instance):
        ControlSurface.__init__(self, c_instance)
        self._sync = Sync(self.song, Live, self.log_message)
        self.log_message("ScoreBridge: started")

    def update_display(self):
        ControlSurface.update_display(self)
        try:
            self._sync.poll()
        except Exception as e:   # noqa: BLE001 - never take Live's surface loop down
            self.log_message("ScoreBridge: %s" % e)

    def disconnect(self):
        self._sync = None
        ControlSurface.disconnect(self)


def create_instance(c_instance):
    return ScoreBridge(c_instance)
