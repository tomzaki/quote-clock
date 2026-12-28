(() => {
  "use strict";

  const { format12Hour, timeToWords } = window.TimeUtils;

  function normalizeNewlines(text) {
    return text.replace(/\\\\|\\r\\n|\\n|\\r/g, (match) => {
      if (match === "\\\\") return "\\";
      return "\n";
    });
  }

  window.createSerialProtocol = function createSerialProtocol({
    state,
    el,
    appendLog,
    setError,
    showToast,
    onAlarmSaveAck,
    updateControlsState,
    updateLiveClock,
    updateMsgCounter,
    updateVolumeLabel,
    populateSongOptions,
    enterRefreshingState,
    exitRefreshingState,
    refreshEpdCanvas,
  }) {
    function notifyAlarmAck(key, value) {
      if (typeof onAlarmSaveAck === "function") {
        onAlarmSaveAck(key, value);
      }
    }

    function applyQuotePayload(payload) {
      const [first = "", highlight = "", last = "", title = "", author = ""] = payload.split("|");
      state.quote = {
        first:     normalizeNewlines(first),
        highlight: normalizeNewlines(highlight),
        last:      normalizeNewlines(last),
        title:     title ? title.trim() : state.quote.title,
        author:    author ? author.trim() : state.quote.author,
      };
      refreshEpdCanvas();
    }

    function handleIncomingLine(rawLine) {
      const line = rawLine.trim();
      if (!line) return;
      appendLog("RX ←", line, line.startsWith("ERR:") ? "log-err" : "log-rx");

      if (line.includes("USB active:")) { exitRefreshingState(); return; }

      let m = line.match(/^OK:\s*Alarm ON at\s*(\d{2}:\d{2})\s*local(?:\s*\(next DS3231\s*(\d{2}:\d{2})\s*ST\))?/i);
      if (m) {
        state.alarmEnabled = true; state.alarmTime = m[1]; state.nextRtcSt = m[2] || "";
        el.alarmTimeInput.value = m[1]; updateControlsState();
        notifyAlarmAck("enabled", true);
        return;
      }
      m = line.match(/^OK:\s*Alarm time updated to\s*(\d{2}:\d{2})\s*local/i);
      if (m) {
        state.alarmTime = m[1]; state.nextRtcSt = "";
        el.alarmTimeInput.value = m[1]; updateControlsState();
        notifyAlarmAck("time", m[1]);
        return;
      }
      m = line.match(/^OK:\s*Alarm set to\s*(\d{2}:\d{2})\s*local(?:\s*\(next DS3231\s*(\d{2}:\d{2})\s*ST\))?/i);
      if (m) {
        state.alarmEnabled = true; state.alarmTime = m[1]; state.nextRtcSt = m[2] || "";
        el.alarmTimeInput.value = m[1]; updateControlsState();
        notifyAlarmAck("time", m[1]);
        return;
      }
      m = line.match(/^OK:\s*Alarm disabled\s*\(stored\s*(\d{2}:\d{2})\s*kept\)/i);
      if (m) {
        state.alarmEnabled = false; state.alarmTime = m[1]; state.nextRtcSt = "";
        el.alarmTimeInput.value = m[1]; updateControlsState();
        notifyAlarmAck("enabled", false);
        return;
      }
      m = line.match(/^OK:\s*Alarm OFF\s*\(stored\s*(\d{2}:\d{2})\s*local\)/i);
      if (m) {
        state.alarmEnabled = false; state.alarmTime = m[1]; state.nextRtcSt = "";
        el.alarmTimeInput.value = m[1]; updateControlsState();
        notifyAlarmAck("enabled", false);
        return;
      }
      m = line.match(/^OK:\s*(\d{4})-(\d{2})-(\d{2})\s+(\d{2}):(\d{2}):(\d{2})/);
      if (m) {
        state.syncedDisplayDate = new Date(Number(m[1]), Number(m[2]) - 1, Number(m[3]), Number(m[4]), Number(m[5]), Number(m[6]));
        updateLiveClock();
        if (state.previewMode) {
          enterRefreshingState(3200, "Simulated e-ink refresh (3s)...");
          setTimeout(() => { if (state.previewMode && state.refreshing) handleIncomingLine("USB active:"); }, 3000);
        } else if (state.displayMode === "BW") {
          enterRefreshingState(5000, "2–4 seconds.");
        } else {
          enterRefreshingState(28000, "15–20 seconds.");
        }
        showToast("Clock synced — display is refreshing", "success"); return;
      }
      // B? readout (no toast)
      m = line.match(/^OK:\s*Birthday\s+(\d{4}-\d{2}-\d{2})$/i);
      if (m) {
        state.birthday = m[1];
        el.bdayDateInput.value = m[1];
        return;
      }
      // B<date> save (shows toast)
      m = line.match(/^OK:\s*Birthday\s+set\s+to\s+(\d{4}-\d{2}-\d{2})$/i);
      if (m) {
        state.birthday = m[1];
        el.bdayDateInput.value = m[1];
        showToast(`Birthday saved: ${m[1]}`, "success");
        return;
      }
      // M? readout (no toast)
      m = line.match(/^OK:\s*BirthdayMsg\s+"(.*)"$/);
      if (m) {
        state.birthdayMsg = m[1];
        el.bdayMsgInput.value = m[1];
        updateMsgCounter();
        return;
      }
      // M <msg> save
      m = line.match(/^OK:\s*BirthdayMsg\s+set\s+to\s+(.*)$/);
      if (m) {
        state.birthdayMsg = m[1];
        el.bdayMsgInput.value = m[1];
        updateMsgCounter();
        return;
      }
      // L? readout
      m = line.match(/^OK:\s*Loops?\s+(\d+)$/i);
      if (m) {
        state.alarmLoops = parseInt(m[1], 10);
        el.alarmLoopsInput.value = String(state.alarmLoops);
        return;
      }
      // L <n> save
      m = line.match(/^OK:\s*Loops?\s+set\s+to\s+(\d+)$/i);
      if (m) {
        state.alarmLoops = parseInt(m[1], 10);
        el.alarmLoopsInput.value = String(state.alarmLoops);
        notifyAlarmAck("loops", state.alarmLoops);
        return;
      }
      // V? readout
      m = line.match(/^OK:\s*Volume\s+(\d+)$/i);
      if (m) {
        state.alarmVolume = parseInt(m[1], 10);
        el.alarmVolumeInput.value = String(state.alarmVolume);
        updateVolumeLabel();
        return;
      }
      // V <n> save
      m = line.match(/^OK:\s*Volume\s+set\s+to\s+(\d+)$/i);
      if (m) {
        state.alarmVolume = parseInt(m[1], 10);
        el.alarmVolumeInput.value = String(state.alarmVolume);
        updateVolumeLabel();
        notifyAlarmAck("volume", state.alarmVolume);
        return;
      }
      // SL? readout: OK: Songs 0=Mardy Bum|1=Other Song
      m = line.match(/^OK:\s*Songs\s+(.+)$/i);
      if (m) {
        const entries = m[1].trim().split("|").map((part) => {
          const eq = part.indexOf("=");
          if (eq === -1) return null;
          const idx = parseInt(part.slice(0, eq).trim(), 10);
          const name = part.slice(eq + 1).trim();
          return Number.isNaN(idx) ? null : { index: idx, name };
        }).filter(Boolean);
        if (entries.length > 0) {
          state.songs = entries;
          populateSongOptions();
        }
        return;
      }
      // S? readout
      m = line.match(/^OK:\s*Song\s+(\d+)\s+\((.+)\)$/i);
      if (m) {
        state.alarmSong = parseInt(m[1], 10);
        populateSongOptions();
        el.alarmSongSelect.value = String(state.alarmSong);
        return;
      }
      // S <n> save
      m = line.match(/^OK:\s*Song\s+set\s+to\s+(\d+)\s+\((.+)\)$/i);
      if (m) {
        state.alarmSong = parseInt(m[1], 10);
        populateSongOptions();
        el.alarmSongSelect.value = String(state.alarmSong);
        notifyAlarmAck("song", { index: state.alarmSong, name: m[2] });
        return;
      }
      // D? readout
      m = line.match(/^OK:\s*Display\s+(BW|BWR)$/i);
      if (m) {
        state.displayMode = m[1].toUpperCase();
        refreshEpdCanvas();
        return;
      }
      m = line.match(/^OK:\s*Temp\s+(-?\d+(?:\.\d+)?)\s*F/i);
      if (m) { state.tempF = parseFloat(m[1]); updateControlsState(); return; }
      m = line.match(/^OK:\s*Battery\s+(\d+(?:\.\d+)?)%/i);
      if (m) { state.battPct = parseFloat(m[1]); updateControlsState(); return; }
      if (line.startsWith("Q:")) { applyQuotePayload(line.slice(2)); return; }
      if (line.startsWith("ERR:")) { setError(line); showToast(line, "error"); }
    }

    function simulateCommand(cmd) {
      appendLog("TX →", cmd, "log-tx");
      setError("");
      setTimeout(() => {
        if (cmd === "A?") {
          handleIncomingLine(state.alarmEnabled
            ? `OK: Alarm ON at ${state.alarmTime} local (next DS3231 ${state.alarmTime} ST)`
            : `OK: Alarm OFF (stored ${state.alarmTime} local)`);
        } else if (cmd === "AON") {
          handleIncomingLine(`OK: Alarm ON at ${state.alarmTime} local (next DS3231 ${state.alarmTime} ST)`);
        } else if (cmd === "AOFF") {
          handleIncomingLine(`OK: Alarm disabled (stored ${state.alarmTime} kept)`);  
        } else if (cmd === "AP" || cmd.startsWith("AP ")) {
          handleIncomingLine("OK: Playing preview");
        } else if (cmd === "AS") {
          handleIncomingLine("OK: Audio stopped");        
        } else if (cmd === "B?") {
          handleIncomingLine(`OK: Birthday ${state.birthday}`);
        } else if (cmd === "BP" || cmd.startsWith("BP ")) {
          handleIncomingLine(cmd.length > 2 ? "OK: Previewing birthday message" : "OK: Birthday preview cleared"); 
        } else if (/^B\d{4}-\d{2}-\d{2}$/.test(cmd)) {
          handleIncomingLine(`OK: Birthday set to ${cmd.slice(1)}`);
        } else if (cmd === "M?") {
          handleIncomingLine(`OK: BirthdayMsg "${state.birthdayMsg}"`);
        } else if (cmd.startsWith("M ")) {
          handleIncomingLine(`OK: BirthdayMsg set to ${cmd.slice(2)}`);
        } else if (cmd === "K?") {
          handleIncomingLine("OK: Temp 70.5 F");
        } else if (cmd === "P?") {
          handleIncomingLine("OK: Battery 94%");
        } else if (/^A\d{2}:\d{2}$/.test(cmd)) {
          const hhmm = cmd.slice(1);
          if (!state.alarmEnabled) {
            handleIncomingLine(`OK: Alarm time updated to ${hhmm} local (alarm remains OFF)`);
          } else {
            handleIncomingLine(`OK: Alarm set to ${hhmm} local (next DS3231 ${hhmm} ST)`);
          }
        } else if (/^T(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}) [1-7]$/.test(cmd)) {
          handleIncomingLine(`OK: ${cmd.slice(1, 20)} (Preview Mode)`);
        } else if (cmd === "Q?") {
          const disp = state.syncedDisplayDate || new Date();
          const timeWords = timeToWords(disp);
          handleIncomingLine(
            `Q:Take your time; it is |${timeWords}|, and the quiet hours belong to the stories we keep.|Sample Literary Preview|Quote Clock`
          );
        } else if (cmd === "L?") {
          handleIncomingLine(`OK: Loops ${state.alarmLoops}`);
        } else if (/^L ([1-9]|10)$/.test(cmd)) {
          handleIncomingLine(`OK: Loops set to ${cmd.slice(2)}`);
        } else if (cmd === "V?") {
          handleIncomingLine(`OK: Volume ${state.alarmVolume}`);
        } else if (/^V (\d+)$/.test(cmd)) {
          const vol = parseInt(cmd.slice(2), 10);
          if (vol < 0 || vol > 100) {
            handleIncomingLine("ERR: Expected V <0-100>");
          } else {
            handleIncomingLine(`OK: Volume set to ${vol}`);
          }
        } else if (cmd === "SL?") {
          const list = (state.songs && state.songs.length > 0 ? state.songs : [{ index: 0, name: "Mardy Bum" }])
            .map((s) => `${s.index}=${s.name}`)
            .join("|");
          handleIncomingLine(`OK: Songs ${list}`);
        } else if (cmd === "S?") {
          const song = (state.songs || []).find((s) => s.index === state.alarmSong) || { index: 0, name: "Mardy Bum" };
          handleIncomingLine(`OK: Song ${song.index} (${song.name})`);
        } else if (cmd === "D?") {
          handleIncomingLine(`OK: Display ${state.displayMode}`);
        } else if (/^S (\d+)$/.test(cmd)) {
          const idx = parseInt(cmd.slice(2), 10);
          const songs = state.songs && state.songs.length > 0 ? state.songs : [{ index: 0, name: "Mardy Bum" }];
          const song = songs.find((s) => s.index === idx);
          if (!song) {
            handleIncomingLine(`ERR: Expected S <0-${songs.length - 1}>`);
          } else {
            handleIncomingLine(`OK: Song set to ${song.index} (${song.name})`);
          }
        } else {
          handleIncomingLine(`ERR: Unknown command '${cmd}'`);
        }
      }, 120);
    }

    async function sendCommand(cmd) {
      const clean = cmd.trim();
      if (!clean) return;
      setError("");
      if (state.previewMode) { simulateCommand(clean); return; }
      if (!state.connected || !state.writer) { showToast("Connect the clock first", "error"); return; }
      try {
        await state.writer.write(new TextEncoder().encode(`${clean}\n`));
        appendLog("TX →", clean, "log-tx");
      } catch (err) {
        const msg = `Serial write failed: ${err.message || err}`;
        appendLog("ERR", msg, "log-err"); setError(msg);
      }
    }

    async function readLoop() {
      const decoder = new TextDecoder();
      try {
        while (state.port && state.port.readable && state.connected) {
          state.reader = state.port.readable.getReader();
          try {
            while (true) {
              const { value, done } = await state.reader.read();
              if (done) break;
              if (value) {
                state.rxBuffer += decoder.decode(value, { stream: true });
                const parts = state.rxBuffer.split(/\r\n|\n|\r/);
                state.rxBuffer = parts.pop() || "";
                for (const p of parts) handleIncomingLine(p);
              }
            }
          } finally {
            state.reader.releaseLock(); state.reader = null;
          }
        }
      } catch (err) {
        if (state.connected) appendLog("SYS", `Read ended: ${err.message || err}`, "log-sys");
      }
    }

    function pollLiveState() {
      ["D?", "A?", "L?", "V?", "SL?", "S?", "Q?", "B?", "M?", "K?", "P?"].forEach((cmd, idx) => {
        setTimeout(() => {
          if (state.connected || state.previewMode) sendCommand(cmd);
        }, 250 + idx * 120);
      });
    }

    async function connectSerial() {
      setError("");
      if (!state.serialSupported) {
        state.previewMode = true; updateControlsState(); pollLiveState();
        showToast("Web Serial unavailable — Preview Mode active", ""); return;
      }
      try {
        const port = await navigator.serial.requestPort();
        await port.open({ baudRate: 115200 });
        state.previewMode = false; state.port = port;
        state.writer = port.writable.getWriter(); state.connected = true; state.rxBuffer = "";
        appendLog("SYS", "Connected at 115200 baud.", "log-sys");
        updateControlsState(); showToast("Quote Clock connected", "success");
        state.readLoopPromise = readLoop();
        pollLiveState();
      } catch (err) {
        if (err && err.name === "NotFoundError") return;
        const msg = (err && err.name === "NetworkError")
          ? "Could not open the port — close any active serial interfaces (e.g. PuTTY) and try again."
          : `Connection failed: ${err.message || err}`;
        setError(msg); appendLog("ERR", msg, "log-err");
      }
    }

    async function disconnectSerial(showMsg = true) {
      state.connected = false; state.tempF = null; state.battPct = null;
      exitRefreshingState();
      try { if (state.reader) await state.reader.cancel(); } catch {}
      try { if (state.readLoopPromise) await state.readLoopPromise; } catch {}
      try { if (state.writer) { state.writer.releaseLock(); state.writer = null; } } catch {}
      try { if (state.port) { await state.port.close(); state.port = null; } } catch {}
      state.displayMode = "BWR"; // ensure default state restored
      appendLog("SYS", "Disconnected.", "log-sys");
      updateControlsState();
      if (showMsg) showToast("Disconnected");
    }

    return {
      sendCommand,
      pollLiveState,
      connectSerial,
      disconnectSerial,
    };
  };
})();