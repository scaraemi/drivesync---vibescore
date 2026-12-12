# ScoreBridge

Una partitura di MuseScore dentro una DAW. È un plugin **VST3** (strumento) per **Windows e macOS**: si mette su una
traccia, si apre il suo editor e la partitura si scrive in **MuseScore** (la versione Drive di questo repository, con
la *modalità DAW*). Il plugin suona la partitura al tempo della DAW e la salva nel progetto della DAW.

```
DAW ── ScoreBridge (VST3) ── suona la partitura (SoundFont) e/o la manda come MIDI ad altri strumenti
             │  127.0.0.1, solo su questo computer
             ▼
        MuseScore Drive in modalità DAW: l'editor (su Windows dentro la finestra del plugin, su macOS a fianco)
```

## Cosa serve

1. **MuseScore Drive** con la modalità DAW (`src/dawbridge`), aperto **una volta** normalmente: scrive dove si trova e
   dove sono i suoi suoni, così il plugin lo trova da solo. Altrimenti c'è il pulsante *MuseScore…* nel plugin.
2. **ScoreBridge.vst3** (release `scorebridge-plugin` di questo repository), copiato nella cartella VST3:
   - Windows: `C:\Program Files\Common Files\VST3` (per tutti) o `%LOCALAPPDATA%\Programs\Common\VST3`
   - macOS: `~/Library/Audio/Plug-Ins/VST3`; un plugin scaricato dal browser è bloccato da Gatekeeper finché non si
     toglie la quarantena: `xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/ScoreBridge.vst3`

## Come si usa

- Si aggiunge **ScoreBridge** come strumento su una traccia e si apre il suo editor.
  - **Windows**: MuseScore si apre *dentro* la finestra del plugin. *Finestra separata* lo stacca (la scelta resta).
  - **macOS**: il plugin è un piccolo pannello e MuseScore si apre in primo piano nella sua finestra; chiudendo il
    pannello la finestra di MuseScore si nasconde. (macOS non permette a un'app di vivere dentro la finestra di
    un'altra.)
- Plugin nuovo, senza partitura: MuseScore mostra *Nuova partitura*. Altrimenti apre quella salvata nel plugin.
- **Ogni modifica** arriva al plugin dopo meno di un secondo (MuseScore la salva da sé, senza domande): la DAW la
  salva col progetto, anche se MuseScore è chiuso. Non serve *Salva* in MuseScore (si può, non fa danni).
- Con la DAW in **play** il cursore di MuseScore segue la posizione della DAW.
- MuseScore si avvia solo quando si apre l'editor: un progetto con dieci partiture si apre subito e suona lo stesso.
  Si chiude da solo quando si toglie il plugin o si chiude la DAW.

### La partitura come MIDI sulla traccia, tempi e metriche nella DAW (REAPER, Ableton Live)

Un VST3 non può mettere una clip sulla sua traccia né cambiare il tempo della DAW: il plugin scrive la partitura in
`<config>/ScoreBridge/sync/<Sync ID>.sb` (formato in `plugin/source/sync.h`, accanto il `.mid`) a ogni modifica, e
uno script della DAW fa il resto. Il parametro *Sync ID* dice allo script qual è il file di ogni plugin (lo decide il
plugin e resta nel progetto: non va toccato).

| | REAPER (`daw/reaper/ScoreBridge_Sync.lua`) | Ableton Live (`daw/ableton/ScoreBridge`, Remote Script) |
|---|---|---|
| Clip | item MIDI «ScoreBridge» dall'inizio del progetto sulla traccia del plugin, con note, programmi, controller, pitch bend (16 canali) | clip «ScoreBridge» nell'Arrangement dall'inizio, con le note (le clip di Live non hanno canali né controller) |
| Tempi | tutti, come marker di tempo del progetto | il primo; gli altri **seguiti durante la riproduzione** (Live non lascia scrivere l'automazione del tempo agli script) |
| Metriche | tutte, come marker | solo la prima |
| Aggiornamento | entro mezzo secondo da ogni modifica in MuseScore | uguale |

- Lo script sostituisce la clip a ogni modifica: modificarla nella DAW non serve, la partitura è in MuseScore. Le
  altre clip della traccia restano.
- Quando la clip c'è, lo script mette il parametro **Source** del plugin su *Track MIDI*: il plugin suona la clip
  della traccia e non più la partitura per conto suo (niente note doppie). Ogni nota della clip prende lo strumento
  della nota della partitura con cui coincide (stesso tasto, stesso momento), così anche una clip a un solo canale
  (Live) o con più di 16 strumenti suona con gli strumenti giusti. Programmi e controller vengono comunque dalla
  partitura. *Source = Score* torna al plugin che suona da solo.
- **Tempo to DAW** (parametro, acceso di base): se ci sono più plugin, i tempi li dà il primo, in ordine di traccia,
  che lo ha acceso.
- La partitura comincia all'inizio del progetto. Una battuta in levare (anacrusi) di MuseScore non ha un'indicazione
  metrica a sé nel MIDI: le stanghette della DAW risultano spostate (le note no).

**REAPER**: *Actions > Show action list > New action > Load ReaScript…*, scegli `ScoreBridge_Sync.lua` ed eseguilo:
resta attivo (eseguirlo di nuovo lo ferma). Per averlo sempre, aggiungilo a `Scripts/__startup.lua`.

**Ableton Live** (11 o 12, senza Max for Live): copia la cartella `ScoreBridge` in *User Library/Remote Scripts*
(Windows `Documenti\Ableton\User Library\Remote Scripts`, macOS `~/Music/Ableton/User Library/Remote Scripts`),
riavvia Live e scegli *ScoreBridge* in *Impostazioni > Link, Tempo & MIDI > Control Surface* (ingresso e uscita
nessuno). Se Live non mostra i parametri del plugin, lo script trova la partitura dal nome della traccia (o, se è
una sola, quella). Clip nell'Arrangement direttamente da Live 12.1.10; prima passa per uno slot vuoto della Session.

Script e plugin sono nella release `scorebridge-plugin`: `ScoreBridge_Sync.lua`, `ScoreBridge-AbletonLive.zip`.

### Il suono

Il plugin suona il **MIDI esportato da MuseScore** (ripetizioni svolte), al tempo della **DAW**: la battuta 1 della
partitura è l'inizio del progetto, e il tempo lo decide la DAW (se la partitura ha un tempo diverso, segue
comunque la DAW). Fermate, salti e loop della DAW funzionano: alla nuova posizione il plugin rimette programma,
controller e le note che stanno suonando.

- **Suoni**: FluidSynth (lo stesso di MuseScore) con **MS Basic**, il SoundFont di MuseScore. *Suoni…* sceglie un
  altro `.sf2`/`.sf3`, per esempio quelli fatti col punto 3 (`samplevst`), che finiscono nella cartella SoundFonts
  di MuseScore. Scegliere di nuovo MS Basic torna al predefinito.
- **MIDI out**: le note della partitura escono anche come MIDI (canali 1-16), per suonarle con altri strumenti
  della DAW (Cubase, Reaper, Studio One, Bitwig instradano il MIDI in uscita di un plugin; Ableton Live no).
- **MIDI in**: le note che arrivano dalla DAW (tastiera) suonano coi suoni del plugin.
- Parametri, automatizzabili: *Volume* (dB), *Sound* (suono interno sì/no), *MIDI out* (sì/no), *Transpose*
  (±24 semitoni; la batteria non si traspone), *Source* (Score / Track MIDI), *Tempo to DAW*. Più *Sync ID*, per
  gli script.

I **Muse Sounds** non passano nella DAW: suonano solo dentro MuseScore. Per averli servirebbe portare l'audio di
MuseScore nel plugin in tempo reale (un ponte audio tra processi): non c'è in questa versione.

## Com'è fatto

| Parte | Dove | Cosa fa |
|---|---|---|
| Plugin | `plugin/source` (C++, [VST3 SDK](https://github.com/steinbergmedia/vst3sdk), MIT) | Processore: lettore MIDI sul clock della DAW (`player.*`), FluidSynth 2.3.3 e stb_vorbis presi da `src/framework/audio/thirdparty` (`synth.*`), stato nel progetto: parametri, SoundFont, `.mscz`, MIDI. Controller: il collegamento con MuseScore (`bridge.*`), l'editor (`view_win.cpp`, `view_mac.mm`) |
| Modalità DAW | `src/dawbridge` nell'app | Legge `SCOREBRIDGE_*` dall'ambiente, si collega al plugin, salva e manda `.mscz` + MIDI a ogni modifica, segue il cursore, incorpora la finestra (Windows), esce senza domande |
| Cursore | `IPlaybackController::seekPlayedTick` | Un tick della linea del tempo svolta (quella del MIDI) |

Il protocollo è in `plugin/source/bridge.h`: TCP solo su `127.0.0.1`, una porta scelta dal sistema e una parola
d'ordine casuale passate a MuseScore nell'ambiente; MuseScore toglie queste variabili appena le legge, così le altre
finestre che apre sono un MuseScore normale.

## Compilare e provare

```
cmake -S plugin -B build -Dvst3sdk_SOURCE_DIR=<vst3sdk> -DCMAKE_BUILD_TYPE=Release -DSCOREBRIDGE_TESTS=ON -DSCOREBRIDGE_HOSTING=ON
cmake --build build --config Release --target ScoreBridge validator sb_tests
build/bin/Release/sb_tests
SCOREBRIDGE_SOUNDFONT="../../share/sound/MS Basic.sf3" build/bin/Release/validator build/VST3/Release/ScoreBridge.vst3
pip install -r requirements-test.txt
SCOREBRIDGE_PLUGIN=build/VST3/Release/ScoreBridge.vst3 SCOREBRIDGE_SOUNDFONT="../../share/sound/MS Basic.sf3" pytest tests
```

Gli script delle DAW hanno test con una controfigura delle API di REAPER (`daw/reaper/test_reaper_sync.lua`, anche
con BPM contati nel denominatore della metrica) e di Live (`daw/ableton/test_ableton_sync.py`); `tests` li esegue e
controlla che leggano quello che il plugin scrive davvero. Non sono provati in REAPER o Live veri.

I test in un host (pedalboard, JUCE) controllano che la partitura suoni al momento giusto, il suono spento, il MIDI
in ingresso, più di 16 canali, e il collegamento con una controfigura di MuseScore (`tests/fake_musescore.py`):
il plugin la avvia con la partitura, lei risponde e manda una partitura nuova col suo MIDI, che il plugin tiene.

Il workflow `ScoreBridge: plugin and tests` fa lo stesso su Windows, macOS e Linux e pubblica `ScoreBridge.vst3.zip`
(un solo bundle per tutti i sistemi) nella release **`scorebridge-plugin`**.

## Limiti

- La modalità DAW è nell'app: serve una build di MuseScore Drive che la contenga (release Drive dopo l'unione).
- Incorporare la finestra di un altro processo (Windows) dipende da Qt e dalla DAW; se dà problemi (fuoco della
  tastiera, ridimensionamento), *Finestra separata* evita la questione. La barra del titolo di MuseScore resta
  visibile anche incorporata.
- Senza gli script il tempo è quello della DAW, non quello della partitura. Con lo script di Ableton i cambi di
  tempo seguono la riproduzione ma non compaiono nell'Arrangement.
- Un MuseScore per ogni plugin aperto in editor (ognuno è un processo a sé: qualche centinaio di MB).
- macOS: binario firmato ad hoc, non notarizzato.
