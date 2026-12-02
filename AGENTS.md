# Regole & Paletti Progetto — MacPlus-Pet (`c:\Users\coiro\Documents\Arduino\Pet`)

Questo file viene caricato automaticamente a ogni sessione in questa cartella e definisce i **paletti obbligatori** per l'agente su questo progetto.

## Paletti Obbligatori

1. **Contesto confinato in questa cartella**
   - Tutto ciò che riguarda il progetto MacPlus-Pet (codice, memoria, regole, skill, documentazione) deve rimanere all'interno di `c:\Users\coiro\Documents\Arduino\Pet`. Non creare file di progetto sparsi altrove.

2. **Lettura preventiva obbligatoria di memoria, paletti e skill**
   - Prima di eseguire **qualsiasi** modifica, compilazione, upload o comando operativo richiesto dall'utente:
     - leggi sempre `MEMORY.md` per avere lo stato aggiornato del progetto;
     - verifica e leggi le skill pertinenti presenti in `.agents/skills/` (in particolare `.agents/skills/macplus-pet-firmware/SKILL.md`).

3. **Programmazione Arduino diretta & conferma per altre azioni**
   - **Compilazione e upload su Arduino/ESP32-C3 (`COM10`)**: l'utente ha autorizzato esplicitamente di compilare e caricare `Pet.ino` **direttamente senza chiedere conferma ogni volta** quando implementa o corregge una richiesta sul firmware.
   - Chiedi invece conferma esplicita prima di azioni distruttive, eliminazione file o operazioni fuori dalla normale modifica/programmazione richiesta.

4. **Aggiornamento obbligatorio di `MEMORY.md`**
   - **Ogni volta** che effettui una modifica importante a `Pet.ino`, al cablaggio, ai parametri di build/upload, alle gesture o dopo un nuovo caricamento firmware riuscito, **devi aggiornare `MEMORY.md`** con:
     - funzionalità aggiunte o modificate;
     - eventuali nuovi parametri `Preferences`, endpoint web o gesture;
     - statistiche aggiornate di Flash/RAM dell'ultimo upload verificato.

## Riferimenti Rapidi del Progetto
- **Memoria di stato**: `MEMORY.md`
- **Skill firmware & upload**: `.agents/skills/macplus-pet-firmware/SKILL.md`
- **Dispositivo**: ESP32-C3 Super Mini (`Geekble Mini ESP32-C3`) su `COM10`
- **FQBN**: `esp32:esp32:Geekble_ESP32C3:PartitionScheme=huge_app`
