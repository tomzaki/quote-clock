(() => {
  "use strict";

  const {
    pad2,
    WEEKDAYS,
    MONTHS,
    ordinal,
    format12Hour,
    timeNowStamp,
    isLocalDstActive,
    getShortTzName,
    buildSyncNowCommand,
    computeCustomCommand,
  } = window.TimeUtils;

  const { renderEpdCanvas } = window.EpdRenderer;

  const el = {
    statusPill:       document.getElementById("statusPill"),
    statusText:       document.getElementById("statusText"),
    connectBtn:       document.getElementById("connectBtn"),
    previewToggleBtn: document.getElementById("previewToggleBtn"),
    unlockWrap:       document.getElementById("unlockWrap"),
    manualUnlockBtn:  document.getElementById("manualUnlockBtn"),
    refreshBar:       document.getElementById("refreshProgressBar"),
    previewBanner:    document.getElementById("previewBanner"),
    errorBanner:      document.getElementById("errorBanner"),

    epdSlot:           document.getElementById("epdSlot"),
    epdBezel:          document.getElementById("epdBezel"),
    epdLightbox:       document.getElementById("epdLightbox"),
    epdLightboxClose:  document.getElementById("epdLightboxClose"),
    epdScreen:         document.getElementById("epdScreen"),
    epdCanvas:         document.getElementById("epdCanvas"),
    epdRefreshOverlay: document.getElementById("epdRefreshOverlay"),
    epdRefreshSub:     document.getElementById("epdRefreshSub"),

    alarmStateText:   document.getElementById("alarmStateText"),
    alarmSubText:     document.getElementById("alarmSubText"),
    alarmToggle:      document.getElementById("alarmToggle"),
    alarmTimeInput:   document.getElementById("alarmTimeInput"),
    saveAlarmBtn:     document.getElementById("saveAlarmBtn"),
    refreshAlarmBtn:  document.getElementById("refreshAlarmBtn"),
    liveTimeText:     document.getElementById("liveTimeText"),
    liveDateText:     document.getElementById("liveDateText"),
    tzPill:           document.getElementById("tzPill"),
    alarmLoopsInput:  document.getElementById("alarmLoopsInput"),
    alarmSongSelect:  document.getElementById("alarmSongSelect"),
    alarmVolumeInput: document.getElementById("alarmVolumeInput"),
    alarmVolumeVal:   document.getElementById("alarmVolumeVal"),
    previewAlarmBtn:  document.getElementById("previewAlarmBtn"),
    syncNowBtn:       document.getElementById("syncNowBtn"),

    customDtInput:    document.getElementById("customDtInput"),
    autoDstCheckbox:  document.getElementById("autoDstCheckbox"),
    customDstWarning: document.getElementById("customDstWarning"),
    customCmdPreview: document.getElementById("customCmdPreview"),
    sendCustomDtBtn:  document.getElementById("sendCustomDtBtn"),

    bdayMsgInput:     document.getElementById("bdayMsgInput"),
    bdayDateInput:    document.getElementById("bdayDateInput"),
    refreshBdayBtn:   document.getElementById("refreshBdayBtn"),
    previewBdayBtn:   document.getElementById("previewBdayBtn"),
    saveBdayBtn:      document.getElementById("saveBdayBtn"),

    msgCharCounter:   document.getElementById("msgCharCounter"),

    rawCmdInput:      document.getElementById("rawCmdInput"),
    sendRawBtn:       document.getElementById("sendRawBtn"),
    serialLog:        document.getElementById("serialLog"),
    copyLogBtn:       document.getElementById("copyLogBtn"),
    clearLogBtn:      document.getElementById("clearLogBtn"),
  };

  const toastStack = (() => {
    const existing = document.getElementById("toastStack");
    if (existing) return existing;
    const stack = document.createElement("div");
    stack.id = "toastStack";
    stack.className = "toast-stack";
    stack.setAttribute("aria-live", "polite");
    document.body.appendChild(stack);
    return stack;
  })();

  const state = {
    serialSupported: ("serial" in navigator),
    connected: false,
    previewMode: false,
    refreshing: false,
    lightboxOpen: false,
    port: null,
    reader: null,
    writer: null,
    readLoopPromise: null,
    rxBuffer: "",
    refreshTimer: null,
    cmdQueue: [],
    cmdQueueTimer: null,
    pendingAlarmSave: null,

    alarmEnabled: true,
    alarmTime: "05:00",
    alarmLoops: 3,
    alarmVolume: 70,
    alarmSong: 0,
    songs: [{ index: 0, name: "Mardy Bum" }],
    nextRtcSt: "",
    syncedDisplayDate: null,
    birthday: "1992-03-02",
    birthdayMsg: "Happy Birthday, Jamie! <3 Tom",
    tempF: null,
    battPct: null,
    charging: false,
    displayMode: "BWR", // "BWR" (3-color, slow) or "BW" (4-gray, fast)
    previewBirthday: false,

    quote: {
      first: "",
      highlight: "Waiting for quote…",
      last: "",
      title: "Quote Clock",
      author: "400x300 E-Ink",
    },
  };

  function showToast(msg, kind = "") {
    const node = document.createElement("div");
    node.className = "toast" + (kind ? ` ${kind}` : "");
    node.textContent = msg;
    toastStack.appendChild(node);
    requestAnimationFrame(() => node.classList.add("visible"));

    setTimeout(() => {
      node.classList.remove("visible");
      setTimeout(() => node.remove(), 220);
    }, 3600);
  }

  function clearCommandQueue() {
    clearTimeout(state.cmdQueueTimer);
    state.cmdQueueTimer = null;
    state.cmdQueue = [];
    state.pendingAlarmSave = null;
  }

  function pumpCommandQueue() {
    if (state.cmdQueueTimer || state.cmdQueue.length === 0) return;
    if (!state.connected && !state.previewMode) {
      state.cmdQueue = [];
      return;
    }

    const { cmd, delayMs } = state.cmdQueue.shift();
    serial.sendCommand(cmd);

    if (state.cmdQueue.length > 0) {
      state.cmdQueueTimer = setTimeout(() => {
        state.cmdQueueTimer = null;
        pumpCommandQueue();
      }, delayMs);
    }
  }

  function queueCommands(cmds, delayMs = 120) {
    const list = Array.isArray(cmds) ? cmds : [cmds];
    for (const cmd of list) {
      state.cmdQueue.push({ cmd, delayMs });
    }
    pumpCommandQueue();
  }

  function setError(msg) {
    el.errorBanner.textContent = msg || "";
    el.errorBanner.classList.toggle("visible", !!msg);
  }

  function appendLog(prefix, text, cls = "") {
    const line = document.createElement("div");
    line.className = `log-line ${cls}`.trim();
    line.textContent = `[${timeNowStamp()}] ${prefix} ${text}`;
    el.serialLog.appendChild(line);
    el.serialLog.scrollTop = el.serialLog.scrollHeight;
  }

  function updateMsgCounter() {
    const len = el.bdayMsgInput.value.length;
    el.msgCharCounter.textContent = `${len}/96`;
    el.msgCharCounter.classList.toggle("near-limit", len >= 85);
  }

  function updateVolumeLabel() {
    const val = parseInt(el.alarmVolumeInput.value, 10);
    const displayVal = Number.isNaN(val) ? state.alarmVolume : val;
    el.alarmVolumeVal.textContent = `${displayVal}%`;
  }

  function populateSongOptions() {
    const currentValue = String(state.alarmSong);
    el.alarmSongSelect.innerHTML = "";
    for (const s of state.songs) {
      const opt = document.createElement("option");
      opt.value = String(s.index);
      opt.textContent = s.name;
      el.alarmSongSelect.appendChild(opt);
    }
    if (!state.songs.some((s) => String(s.index) === currentValue)) {
      const fallback = document.createElement("option");
      fallback.value = currentValue;
      fallback.textContent = `Track ${currentValue}`;
      el.alarmSongSelect.appendChild(fallback);
    }
    el.alarmSongSelect.value = currentValue;
  }

  function openEpdLightbox() {
    if (state.lightboxOpen) return;
    state.lightboxOpen = true;
    el.epdLightbox.appendChild(el.epdBezel);
    el.epdLightbox.classList.add("open");
    el.epdLightbox.setAttribute("aria-hidden", "false");
    el.epdBezel.setAttribute("aria-label", "Expanded e-ink display");
    el.epdBezel.removeAttribute("title");
    el.epdLightboxClose.focus();
  }

  function closeEpdLightbox() {
    if (!state.lightboxOpen) return;
    state.lightboxOpen = false;
    el.epdSlot.appendChild(el.epdBezel);
    el.epdLightbox.classList.remove("open");
    el.epdLightbox.setAttribute("aria-hidden", "true");
    el.epdBezel.setAttribute("aria-label", "Expand simulated e-ink display");
    el.epdBezel.setAttribute("title", "Click to expand");
    el.epdBezel.focus();
  }

  function refreshEpdCanvas() {
    const disp = state.syncedDisplayDate || new Date();
    const headerLeft = `Today is ${WEEKDAYS[disp.getDay()]}, ${MONTHS[disp.getMonth()]} ${ordinal(disp.getDate())}, ${disp.getFullYear()}`;
    const formatted = format12Hour(state.alarmTime);
    const alarmStr = state.alarmEnabled ? `Alarm ON · ${formatted}` : `Alarm OFF · ${formatted}`;

    const [, bdayM, bdayD] = (state.birthday || "").split("-").map(Number);
    const isActualBirthday =
      bdayM > 0 &&
      bdayD > 0 &&
      disp.getMonth() + 1 === bdayM &&
      disp.getDate() === bdayD;

    const activeBdayMsg = state.previewBirthday
      ? (el.bdayMsgInput ? el.bdayMsgInput.value.trim() : state.birthdayMsg)
      : (isActualBirthday ? state.birthdayMsg : "");

    renderEpdCanvas(el.epdCanvas, {
      first: state.quote.first,
      timeCase: state.quote.highlight,
      last: state.quote.last,
      title: state.quote.title,
      author: state.quote.author,
      headerLeft,
      tempF: state.tempF,
      battPct: state.battPct,
      charging: Boolean(state.charging),
      alarmStr,
      alarmOn: state.alarmEnabled,
      displayMode: state.displayMode,
      birthdayMsg: activeBdayMsg,
    });
  }

  function updateControlsState() {
    const active = Boolean(state.connected || state.previewMode);
    const formatted = format12Hour(state.alarmTime);

    document.querySelectorAll("[data-requires-conn]").forEach((node) => {
      node.disabled = !active || state.refreshing;
    });

    el.statusPill.className = "status-pill" + (
      state.refreshing ? " refreshing"
      : state.connected ? " connected"
      : state.previewMode ? " preview"
      : ""
    );
    el.statusText.textContent = state.refreshing
      ? "Refreshing…"
      : state.connected
      ? "Connected"
      : state.previewMode
      ? "Preview Mode"
      : "Disconnected";

    el.connectBtn.textContent = state.connected ? "Disconnect" : "Connect Clock";
    el.previewToggleBtn.textContent = state.previewMode ? "Exit Preview Mode" : "Try Preview Mode";
    el.previewToggleBtn.disabled = Boolean(state.connected);
    el.previewToggleBtn.title = state.connected
      ? "Disconnect from the clock before entering Preview Mode"
      : "";
    el.previewBanner.classList.toggle("visible", state.previewMode);
    el.epdScreen.classList.toggle("disconnected", !active);
    el.epdRefreshOverlay.classList.toggle("visible", state.refreshing);
    el.refreshBar.classList.toggle("visible", state.refreshing);
    el.unlockWrap.style.display = state.refreshing ? "inline" : "none";

    el.alarmToggle.checked = Boolean(state.alarmEnabled);
    el.alarmStateText.textContent = state.alarmEnabled
      ? `ON · ${formatted}`
      : `OFF · ${formatted}`;
    if (state.alarmEnabled) {
      el.alarmSubText.textContent = state.nextRtcSt
        ? `Next RTC trigger: ${state.nextRtcSt} ST`
        : (active ? "Daily local alarm enabled" : "Connect clock to read live status");
    } else {
      el.alarmSubText.textContent = active
        ? "Alarm paused (time preserved)"
        : "Connect clock to read live status";
    }

    el.alarmVolumeInput.value = String(state.alarmVolume);
    updateVolumeLabel();
    populateSongOptions();

    refreshEpdCanvas();
  }

  function updateLiveClock() {
    const now = new Date();
    el.liveTimeText.textContent = now.toLocaleTimeString(undefined, { hour: "numeric", minute: "2-digit", second: "2-digit" });
    el.liveDateText.textContent = `${WEEKDAYS[now.getDay()]}, ${MONTHS[now.getMonth()]} ${ordinal(now.getDate())}, ${now.getFullYear()}`;
    const tz = getShortTzName(now);
    el.tzPill.textContent = isLocalDstActive(now) ? `${tz} · Daylight Saving — auto-adjusts` : `${tz} · Standard Time`;
    refreshEpdCanvas();
  }

  function enterRefreshingState(durationFallbackMs = 28000, subText = "15–20 seconds.") {
    state.refreshing = true;
    el.epdRefreshSub.textContent = subText;
    clearTimeout(state.refreshTimer);
    state.refreshTimer = setTimeout(() => {
      if (state.refreshing) {
        state.refreshing = false;
        appendLog("SYS", "Fallback auto-unlock triggered after refresh timeout.", "log-sys");
        updateControlsState();
      }
    }, durationFallbackMs);
    updateControlsState();
  }

  function exitRefreshingState() {
    if (!state.refreshing) return;
    state.refreshing = false;
    clearTimeout(state.refreshTimer);
    updateControlsState();
  }

  function flushAlarmSaveToasts() {
    const batch = state.pendingAlarmSave;
    if (!batch) return;
    clearTimeout(batch.flushTimer);
    state.pendingAlarmSave = null;

    const toasts = [];
    if (batch.changed.time) {
      toasts.push(`Alarm time saved: ${format12Hour(batch.target.time)}`);
    }
    if (batch.changed.volume) {
      toasts.push(`Alarm volume saved: ${batch.target.volume}%`);
    }
    if (batch.changed.song) {
      const songObj = state.songs.find((s) => s.index === batch.target.song);
      const songName = songObj ? songObj.name : `Track ${batch.target.song}`;
      toasts.push(`Alarm song saved: ${songName}`);
    }
    if (batch.changed.loops) {
      toasts.push(`Alarm loops saved: ${batch.target.loops}`);
    }
    if (batch.changed.enabled) {
      toasts.push(batch.target.enabled ? "Alarm turned ON" : "Alarm turned OFF");
    }

    if (toasts.length === 0) {
      showToast("No alarm changes to save", "");
      return;
    }

    toasts.forEach((msg, idx) => {
      setTimeout(() => showToast(msg, "success"), idx * 70);
    });
  }

  function onAlarmSaveAck(key, value) {
    const batch = state.pendingAlarmSave;
    if (!batch) return;
    batch.acked.add(key);
    if (key === "song" && value && typeof value === "object") {
      batch.target.song = value.index;
    }
    if (batch.acked.size >= batch.expectedKeys.size) {
      flushAlarmSaveToasts();
    }
  }

  const serial = window.createSerialProtocol({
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
  });

  if (state.serialSupported) {
    navigator.serial.addEventListener("disconnect", (event) => {
      if (state.port && event.target === state.port) {
        clearCommandQueue();
        appendLog("SYS", "USB device unplugged.", "log-sys");
        serial.disconnectSerial(false);
        showToast("Clock unplugged", "error");
      }
    });
  }

  // Lightbox listeners
  window.addEventListener("keydown", (e) => {
    if (e.key === "Escape" && state.lightboxOpen) {
      e.preventDefault();
      e.stopPropagation();
      closeEpdLightbox();
    }
  }, true);
  el.epdBezel.addEventListener("click", () => {
    if (!state.lightboxOpen) openEpdLightbox();
  });
  el.epdBezel.addEventListener("keydown", (e) => {
    if (!state.lightboxOpen && (e.key === "Enter" || e.key === " ")) {
      e.preventDefault();
      openEpdLightbox();
    }
  });
  el.epdLightboxClose.addEventListener("click", closeEpdLightbox);
  el.epdLightbox.addEventListener("click", (e) => {
    if (e.target === el.epdLightbox) closeEpdLightbox();
  });

  // Control listeners
  el.connectBtn.addEventListener("click", () => {
    clearCommandQueue();
    return state.connected ? serial.disconnectSerial(true) : serial.connectSerial();
  });

  el.previewToggleBtn.addEventListener("click", () => {
    if (state.connected) return;
    clearCommandQueue();
    state.previewMode = !state.previewMode; setError(""); exitRefreshingState();
    if (state.previewMode) {
      state.displayMode = "BWR"; // Always use red accent in Preview Mode
      appendLog("SYS", "Preview Mode enabled.", "log-sys");
      serial.pollLiveState();
    } else {
      state.tempF = null; state.battPct = null;
      appendLog("SYS", "Exited Preview Mode.", "log-sys");
    }
    updateControlsState();
  });

  el.manualUnlockBtn.addEventListener("click", () => {
    exitRefreshingState();
    appendLog("SYS", "Controls manually unlocked.", "log-sys");
  });

  el.refreshAlarmBtn.addEventListener("click", () => {
    queueCommands(["A?", "L?", "V?", "SL?", "S?"], 120);
  });

  el.alarmVolumeInput.addEventListener("input", updateVolumeLabel);

  let isPreviewPlaying = false;

  el.previewAlarmBtn.addEventListener("click", () => {
    if (isPreviewPlaying) {
      queueCommands("AS");
      isPreviewPlaying = false;
      el.previewAlarmBtn.textContent = "Preview";
    } else {
      const songVal = parseInt(el.alarmSongSelect.value, 10) || 0;
      const volVal  = parseInt(el.alarmVolumeInput.value, 10) || 0;
      queueCommands(`AP ${songVal} ${volVal}`);
      isPreviewPlaying = true;
      el.previewAlarmBtn.textContent = "Stop";
    }
  });

  el.saveAlarmBtn.addEventListener("click", () => {
    const timeVal = el.alarmTimeInput.value;
    const loopsVal = parseInt(el.alarmLoopsInput.value, 10);
    const volVal = parseInt(el.alarmVolumeInput.value, 10);
    const songVal = parseInt(el.alarmSongSelect.value, 10);
    const enabledVal = Boolean(el.alarmToggle.checked);

    if (!/^\d{2}:\d{2}$/.test(timeVal)) {
      showToast("Pick a valid alarm time", "error");
      return;
    }
    if (Number.isNaN(loopsVal) || loopsVal < 1 || loopsVal > 10) {
      showToast("Loops must be between 1 and 10", "error");
      return;
    }
    if (Number.isNaN(volVal) || volVal < 0 || volVal > 100) {
      showToast("Volume must be between 0 and 100", "error");
      return;
    }
    if (Number.isNaN(songVal) || songVal < 0) {
      showToast("Pick a valid alarm song", "error");
      return;
    }

    const changed = {
      time:    timeVal !== state.alarmTime,
      loops:   loopsVal !== state.alarmLoops,
      volume:  volVal !== state.alarmVolume,
      song:    songVal !== state.alarmSong,
      enabled: enabledVal !== Boolean(state.alarmEnabled),
    };

    const cmds = [];
    const expectedKeys = new Set();

    if (changed.time) {
      cmds.push(`A${timeVal}`);
      expectedKeys.add("time");
    }
    if (changed.loops) {
      cmds.push(`L ${loopsVal}`);
      expectedKeys.add("loops");
    }
    if (changed.volume) {
      cmds.push(`V ${volVal}`);
      expectedKeys.add("volume");
    }
    if (changed.song) {
      cmds.push(`S ${songVal}`);
      expectedKeys.add("song");
    }
    if (changed.enabled) {
      cmds.push(enabledVal ? "AON" : "AOFF");
      expectedKeys.add("enabled");
    }

    if (cmds.length === 0) {
      showToast("No alarm changes to save", "");
      return;
    }

    queueCommands(cmds, 140);
    state.pendingAlarmSave = {
      changed,
      target: { time: timeVal, loops: loopsVal, volume: volVal, song: songVal, enabled: enabledVal },
      expectedKeys,
      acked: new Set(),
      flushTimer: setTimeout(flushAlarmSaveToasts, cmds.length * 140 + 900),
    };
  });

  el.syncNowBtn.addEventListener("click", () => queueCommands(buildSyncNowCommand()));

  el.refreshBdayBtn.addEventListener("click", () => {
    queueCommands(["B?", "M?"], 100);
  });

  el.previewBdayBtn.addEventListener("click", () => {
    state.previewBirthday = !state.previewBirthday;
    el.previewBdayBtn.textContent = state.previewBirthday ? "Exit Preview" : "Preview";
    refreshEpdCanvas();

    if (state.connected || state.previewMode) {
      if (state.previewBirthday) {
        const msg = el.bdayMsgInput.value.replace(/\r\n|\r|\n/g, " ").trim() || state.birthdayMsg;
        queueCommands(msg ? `BP ${msg}` : "BP");
      } else {
        queueCommands("BP");
      }
    }
  });

  el.saveBdayBtn.addEventListener("click", () => {
    const dateVal = el.bdayDateInput.value;
    const msg = el.bdayMsgInput.value.replace(/\r\n|\r|\n/g, " ").trim();

    if (!/^\d{4}-\d{2}-\d{2}$/.test(dateVal)) {
      showToast("Pick a valid birthday date", "error");
      return;
    }
    if (!msg) {
      showToast("Message cannot be empty", "error");
      return;
    }
    if (msg.includes("|")) {
      showToast("Message cannot contain '|'", "error");
      return;
    }

    queueCommands([`B${dateVal}`, `M ${msg}`], 100);
  });

  el.bdayDateInput.addEventListener("keydown", (e) => {
    if (e.key === "Enter") { e.preventDefault(); el.saveBdayBtn.click(); }
  });

  el.bdayMsgInput.addEventListener("input", () => {
    const cleaned = el.bdayMsgInput.value.replace(/\r\n|\r|\n/g, " ");
    if (cleaned !== el.bdayMsgInput.value) {
      el.bdayMsgInput.value = cleaned;
    }
    updateMsgCounter();
    refreshEpdCanvas();
  });
  el.bdayMsgInput.addEventListener("keydown", (e) => {
    if (e.key === "Enter") {
      e.preventDefault();
      el.saveBdayBtn.click();
    }
  });

  function updateCustomPreview() {
    const { cmd, warning } = computeCustomCommand(el.customDtInput.value, el.autoDstCheckbox.checked);
    el.customDstWarning.textContent = warning;
    el.customDstWarning.classList.toggle("visible", Boolean(warning));
    el.customCmdPreview.textContent = cmd ? `Command preview: ${cmd}` : "Command preview: (pick a date and time)";
  }
  el.customDtInput.addEventListener("input", updateCustomPreview);
  el.autoDstCheckbox.addEventListener("change", updateCustomPreview);
  el.sendCustomDtBtn.addEventListener("click", () => {
    const { cmd } = computeCustomCommand(el.customDtInput.value, el.autoDstCheckbox.checked);
    if (!cmd) { showToast("Choose a valid custom date and time", "error"); return; }
    queueCommands(cmd);
  });
  el.sendRawBtn.addEventListener("click", () => {
    const cmd = el.rawCmdInput.value.trim();
    if (cmd) queueCommands(cmd);
  });
  el.rawCmdInput.addEventListener("keydown", (e) => {
    if (e.key === "Enter") { e.preventDefault(); el.sendRawBtn.click(); }
  });

  el.copyLogBtn.addEventListener("click", async () => {
    const text = el.serialLog.innerText.trim();
    if (!text) { showToast("Log is empty"); return; }
    try {
      if (navigator.clipboard && navigator.clipboard.writeText) {
        await navigator.clipboard.writeText(text);
      } else {
        const ta = document.createElement("textarea");
        ta.value = text;
        ta.style.position = "fixed";
        ta.style.opacity = "0";
        document.body.appendChild(ta);
        ta.select();
        document.execCommand("copy");
        document.body.removeChild(ta);
      }
      showToast("Log copied to clipboard", "success");
    } catch {
      showToast("Could not copy log", "error");
    }
  });
  el.clearLogBtn.addEventListener("click", () => { el.serialLog.textContent = ""; });

  // Init
  const now = new Date();
  el.customDtInput.value = `${now.getFullYear()}-${pad2(now.getMonth() + 1)}-${pad2(now.getDate())}T${pad2(now.getHours())}:${pad2(now.getMinutes())}:${pad2(now.getSeconds())}`;
  updateCustomPreview();
  updateMsgCounter();
  updateVolumeLabel();
  populateSongOptions();
  if (!state.serialSupported) {
    state.previewMode = true;
    appendLog("SYS", "Web Serial API not detected — started in Preview Mode.", "log-sys");
    serial.pollLiveState();
  } else {
    appendLog("SYS", "Ready. Click Connect Clock to select your RP2040 COM port (115200 baud).", "log-sys");
  }
  updateLiveClock();
  setInterval(updateLiveClock, 1000);
  updateControlsState();
})();