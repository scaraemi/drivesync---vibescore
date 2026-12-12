# MuseScore e VibeScore con un Drive condiviso

Questo repository è un fork di [VibeScore](https://github.com/m1omg/vibescore). VibeScore è a sua volta
[MuseScore Studio](https://github.com/musescore/MuseScore) 4.7 adattato a telefoni e tablet.

Lo scopo è usare **le stesse partiture su computer (Windows, macOS) e telefono/tablet (Android)**, tenute in una
cartella Google Drive condivisa. Il fork aggiunge anche strumenti per studiarle e trasformarle. L'app desktop resta
MuseScore Studio con le aggiunte; l'app Android è VibeScore con le stesse aggiunte.

Progetto indipendente: non è affiliato a Muse Group / MuseScore Limited né al progetto VibeScore. Licenza GPL v3,
come MuseScore.

## Gli obiettivi e dove sono arrivati

| # | Obiettivo | Stato | Branch |
|---|---|---|---|
| 1 | **Drive condiviso** integrato in MuseScore (Windows, macOS) e VibeScore (Android) | Rilasciato, in uso | `drive` |
| 2 | **Convertitore** di file musicali (PDF, foto di spartiti, audio WAV/MP3, MIDI, MusicXML…) in `.mscz` / `.mid` | Funzionante, separato dalle app rilasciate | `scoreconvert` |
| 3 | **Strumenti dai propri campioni**: da una registrazione audio a un SoundFont / VST3 suonabile via MIDI | Funzionante, separato dalle app rilasciate | `samplevst` |
| 4 | **MuseScore come plugin VST** da usare dentro una DAW | Da iniziare | — |

## Scaricare e installare

Tutto si trova nell'ultima [release](https://github.com/scaraemi/drivesync---vibescore/releases/latest) (tag `drive-…`):

| File | Per |
|---|---|
| `VibeScore-Drive-android-arm64.apk` | Android 9 o successivo. Va aperto sul telefono, consentendo l'installazione di app da quella sorgente |
| `MuseScore-Drive-windows-x64.msi` | Windows 10/11 a 64 bit. Se compare SmartScreen: *Ulteriori informazioni → Esegui comunque* (il pacchetto non è firmato) |
| `MuseScore-Drive-macos.dmg` | macOS (Intel e Apple Silicon). L'app non è firmata da Apple: al primo avvio macOS la blocca, vedi [Aprire l'app su macOS](#aprire-lapp-su-macos) |
| `*symbols*`, `SHA256SUMS.txt` | Servono solo a leggere i rapporti di crash e a verificare i download |

### Aprire l'app su macOS

L'app non è firmata da uno sviluppatore registrato presso Apple, quindi al primo avvio macOS la blocca. Si sblocca una
volta sola.

1. Apri il `.dmg` e trascina l'app in **Applicazioni**.
2. Fai doppio clic sull'app. Compare un avviso, scegli **Fine** o **OK** (non *Sposta nel Cestino*).
3. Sblocca l'app, a seconda della versione di macOS:
   - **macOS 13 Ventura o successivo:** menu  → **Impostazioni di Sistema** → **Privacy e sicurezza** nella barra a
     sinistra. Scorri **fino in fondo**, alla sezione **Sicurezza**: c'è la riga sull'app bloccata con il pulsante
     **Apri comunque**. Poi conferma con **Apri** e la password del Mac. Il pulsante resta per circa un'ora dopo il
     tentativo di apertura: se non c'è, ripeti il passo 2.
   - **macOS 12 Monterey o precedente:** menu  → **Preferenze di Sistema** → **Sicurezza e Privacy** → scheda
     **Generali** → **Apri comunque**. Oppure clic destro sull'app → **Apri** → **Apri**.

**Se dice che l'app "è danneggiata"**, oppure il pulsante *Apri comunque* non compare, usa il Terminale
(Applicazioni → Utility → Terminale), incolla questa riga e premi Invio:

```
xattr -dr com.apple.quarantine /Applications/MuseScore*.app
```

Poi apri l'app normalmente. Il comando toglie solo il segno "scaricato da internet" che fa scattare il blocco.

Sui Mac con chip Apple (M1 e successivi) al primo avvio macOS può chiedere di installare **Rosetta**: accetta, serve
perché l'app è compilata per Intel.

Dopo la prima installazione **gli aggiornamenti arrivano dall'app**. Il controllo avviene all'avvio, al ritorno in
primo piano e ogni 2 ore. Ogni aggiornamento ha un'opzione *Non chiedermelo più*. Su Android si scarica e si
installa direttamente dall'app.

## 1. Il Drive condiviso

- La tab **Drive** è nella pagina Partiture. Lì si accede con Google, si sceglie la cartella e si avvia la
  sincronizzazione. La tab mostra anche le partiture della cartella e gli eventuali problemi dell'ultima sync.
- La sincronizzazione è **bidirezionale** e riguarda solo le partiture `.mscz` e i loro livelli di analisi
  `.vsanalysis`. Gli altri file nella cartella non vengono toccati.
- Si sincronizza da sola:
  - all'avvio e al ritorno in primo piano;
  - dopo il salvataggio di una partitura della cartella;
  - alla chiusura.
- **Conflitti**: se la stessa partitura è stata modificata su due dispositivi, si tengono entrambe le versioni. Quella
  locale prende il nome `Brano (conflict PC 2026-11-07 0915).mscz`. Niente viene sovrascritto senza controllo.
- **Cancellazioni recuperabili**: su Drive i file vanno nel cestino, sul dispositivo in `.drivesync/trash/`. Se
  sparirebbe più di metà dei file, la sync si ferma (protezione da cartella sbagliata o permessi persi).
- Per portare su Drive partiture che non ci sono ancora:
  - *File → Salva su Drive*;
  - sul computer, *Aggiungi dal computer* nella tab Drive;
  - nella Libreria, *Copia su Drive*.
- La partitura aperta non viene mai sostituita, rinominata o cancellata mentre la si usa.

Per accedere serve un account Google con accesso alla cartella condivisa.

## Lo strumento di analisi

Si attiva con il pulsante **Analisi** sopra la partitura. Serve a scrivere e disegnare sullo spartito senza
modificarlo, come su una slide.

- **Livelli per persona**: ogni account Google ha il proprio livello, salvato accanto alla partitura come
  `Brano.<id>.vsanalysis` e sincronizzato con il Drive. Le annotazioni degli altri si vedono e si possono nascondere,
  ma non modificare.
- **Strumenti**:
  - selezione, mano libera, linea, freccia, cerchio, testo e gomma;
  - **curva** come quella di PowerPoint: un clic per punto, clic sull'ultimo punto per finire, clic sul primo per
    chiudere; poi ogni punto si può trascinare;
  - dal menu **Forme**: rettangolo, evidenziatore, triangolo, doppia freccia, arco, parentesi, rombo, pentagono,
    esagono, stella, fumetto, freccia curva, croce;
  - simboli musicali.
- **Modifica**:
  - maniglie per ridimensionare e ruotare;
  - copia, taglia e incolla; annulla e ripeti;
  - griglia visibile e aggancio facoltativi, con il passo regolabile.
- **Pannello proprietà** (con un oggetto selezionato):
  - testo su più righe: grassetto, corsivo, sottolineato, allineamento, dimensione e carattere;
  - colore, riempimento, opacità, spessore e tratteggio;
  - rotazione; porta in primo piano o sullo sfondo.
- Gli oggetti sono agganciati a battuta e pentagramma, quindi seguono la musica quando l'impaginazione cambia.
- **Esporta PDF** produce la partitura con i disegni (`Brano (analysis).pdf`).

## Altre modifiche rispetto a VibeScore / MuseScore

- Android:
  - tastiera su schermo per ogni campo di testo, senza coprire il testo;
  - copia e incolla dei contenuti della partitura;
  - più spazio alla partitura sui telefoni;
  - all'avvio si parte dalla Home e non dall'ultima partitura;
  - correzioni a finestre e dialoghi (*Personalizza kit*, *Stile*, colori…) che chiudevano l'app.
- Il copia e incolla su Windows non manda più in crash.
- Rapporti di crash su Android e Windows: *Esporta diagnostica* raccoglie il necessario per capire cosa è successo.
- Release anche per macOS (`.dmg`).

## 2. Il convertitore in partitura (branch `scoreconvert`)

Il servizio converte in `.mscz` e `.mid` questi file:

| Ingresso | Qualità attesa |
|---|---|
| MIDI, MusicXML, Guitar Pro, MEI, ABC… | Esatta |
| PDF e scansioni stampate (Audiveris) | Buona su stampa pulita |
| Foto da telefono | Discreta, se la foto è dritta e a fuoco |
| Manoscritti | Sperimentale |
| Audio WAV/MP3/M4A/OGG/video | Sperimentale: note giuste, ritmo da rivedere |

Funziona senza server, tramite il Drive:
1. I file si mettono nella cartella Drive `Da convertire`.
2. Un workflow di GitHub Actions la controlla ogni 10 minuti.
3. Il `.mscz` finisce tra le partiture e la sync lo porta su tutti i dispositivi.

Dettagli in `services/scoreconvert` sul branch.

## 3. Strumenti dai propri campioni (branch `samplevst`)

Si caricano una o più registrazioni, ad esempio una nota di violino, più note o una batteria. Il risultato sono:
- un **SoundFont** (`.sf2`) per MuseScore e VibeScore;
- un **VST3** per MuseScore e qualsiasi DAW su Windows, macOS e Linux.

Su questi strumenti:
- le note sono riconosciute dal suono o dal nome del file (`violino_A4.wav`);
- i suoni tenuti ricevono un loop;
- i suoni di batteria vanno sui tasti General MIDI.

Anche qui passa tutto dal Drive:
1. I campioni si mettono nella cartella `Nuovo strumento`.
2. Gli strumenti pronti arrivano in `Strumenti`.
3. Le app li installano da sole.

Dettagli in `services/samplevst` sul branch.

## 4. MuseScore come plugin per DAW

Non ancora iniziato. L'idea: usare le partiture e la riproduzione di MuseScore dentro una DAW come plugin VST3,
sincronizzato con il tempo e il trasporto della DAW.

## Per chi sviluppa

| Branch | Ruolo |
|---|---|
| `drive` | Lavoro corrente sulle app (Drive, analisi, correzioni) |
| `vibescore` | Branch predefinito; segue `drive` |
| `drive-release` | Un push qui compila Android, Windows e macOS e pubblica la release |
| `drive-release-macos` | Ricompila solo macOS e aggiunge il `.dmg` all'ultima release |
| `scoreconvert`, `samplevst` | Obiettivi 2 e 3 |

- Il codice del Drive è in `src/drive` (core di sincronizzazione in `src/drive/internal/core`); l'analisi è in
  `src/analysis`.
- Il workflow `sync_upstream.yml` porta dentro ogni settimana gli aggiornamenti di VibeScore e l'ultima versione
  MuseScore 4.7.x. Se un merge va in conflitto, si salta e va fatto a mano.
- Le credenziali Google sono passate alla build come secrets di GitHub Actions: `VS_DRIVE_CLIENT_ID`,
  `VS_DRIVE_CLIENT_SECRET`, `VS_DRIVE_FOLDER_ID`.
- Per come usare VibeScore su touch screen, vedi il [README di VibeScore](../README.md).
