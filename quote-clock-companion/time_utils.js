(() => {
  "use strict";

  const pad2 = (n) => String(n).padStart(2, "0");
  const WEEKDAYS = ["Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"];
  const MONTHS   = ["January", "February", "March", "April", "May", "June",
                    "July", "August", "September", "October", "November", "December"];

  function timeToWords(date) {
    const ones = ["", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine",
                  "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen",
                  "seventeen", "eighteen", "nineteen"];
    const tens = ["", "", "twenty", "thirty", "forty", "fifty"];

    const h = date.getHours() % 12 || 12;
    const m = date.getMinutes();

    const hWord = ones[h];
    if (m === 0) return `${hWord} o'clock`;
    if (m < 10) return `${hWord} oh ${ones[m]}`;
    if (m < 20) return `${hWord} ${ones[m]}`;
    const t = Math.floor(m / 10);
    const o = m % 10;
    return o === 0 ? `${hWord} ${tens[t]}` : `${hWord} ${tens[t]}-${ones[o]}`;
  }

  function ordinal(d) {
    if (d >= 11 && d <= 13) return `${d}th`;
    switch (d % 10) {
      case 1: return `${d}st`;
      case 2: return `${d}nd`;
      case 3: return `${d}rd`;
      default: return `${d}th`;
    }
  }

  function format12Hour(hhmm) {
    const [hStr, mStr] = hhmm.split(":");
    let h = parseInt(hStr, 10);
    const m = parseInt(mStr, 10);
    if (Number.isNaN(h) || Number.isNaN(m)) return hhmm;
    const suffix = h >= 12 ? "PM" : "AM";
    h = h % 12 || 12;
    return `${h}:${pad2(m)} ${suffix}`;
  }

  function timeNowStamp() {
    const d = new Date();
    return `${pad2(d.getHours())}:${pad2(d.getMinutes())}:${pad2(d.getSeconds())}`;
  }

  function isLocalDstActive(date) {
    const y = date.getFullYear();
    const stdOff = Math.max(new Date(y, 0, 1).getTimezoneOffset(), new Date(y, 6, 1).getTimezoneOffset());
    return date.getTimezoneOffset() < stdOff;
  }

  function getShortTzName(date) {
    try {
      const parts = new Intl.DateTimeFormat(undefined, { timeZoneName: "short" }).formatToParts(date);
      const tz = parts.find((p) => p.type === "timeZoneName");
      return tz ? tz.value : "Local";
    } catch { return "Local"; }
  }

  function buildSyncNowCommand() {
    const target = new Date(Date.now() + 2000);
    const y = target.getFullYear(), m = target.getMonth(), d = target.getDate();
    const H = target.getHours(), M = target.getMinutes(), S = target.getSeconds();
    const stdOff = Math.max(new Date(y, 0, 1).getTimezoneOffset(), new Date(y, 6, 1).getTimezoneOffset());
    const stUtc = new Date(Date.UTC(y, m, d, H, M - (stdOff - target.getTimezoneOffset()), S));
    const isoW = stUtc.getUTCDay() === 0 ? 7 : stUtc.getUTCDay();
    return `T${stUtc.getUTCFullYear()}-${pad2(stUtc.getUTCMonth() + 1)}-${pad2(stUtc.getUTCDate())} ` +
           `${pad2(stUtc.getUTCHours())}:${pad2(stUtc.getUTCMinutes())}:${pad2(stUtc.getUTCSeconds())} ${isoW}`;
  }

  function nthSundayOfMonth(year, monthIndex0, n) {
    const firstDay = new Date(Date.UTC(year, monthIndex0, 1)).getUTCDay();
    return 1 + ((7 - firstDay) % 7) + (n - 1) * 7;
  }

  function evaluateUsDstLocal(y, m1, d, H) {
    if (m1 < 3 || m1 > 11) return { isDst: false, isAmbiguous: false, isSkipped: false };
    if (m1 > 3 && m1 < 11) return { isDst: true, isAmbiguous: false, isSkipped: false };
    if (m1 === 3) {
      const sun = nthSundayOfMonth(y, 2, 2);
      if (d < sun || (d === sun && H < 2)) return { isDst: false, isAmbiguous: false, isSkipped: false };
      return { isDst: true, isAmbiguous: false, isSkipped: d === sun && H === 2 };
    }
    const sun = nthSundayOfMonth(y, 10, 1);
    if (d > sun || (d === sun && H >= 2)) return { isDst: false, isAmbiguous: false, isSkipped: false };
    return { isDst: true, isAmbiguous: d === sun && H === 1, isSkipped: false };
  }

  function computeCustomCommand(val, autoDst) {
    if (!val) return { cmd: "", warning: "" };
    const [datePart, timePart] = val.split("T");
    if (!datePart || !timePart) return { cmd: "", warning: "" };
    const [y, m1, d] = datePart.split("-").map(Number);
    const tParts = timePart.split(":").map(Number);
    const H = tParts[0] || 0, M = tParts[1] || 0, S = tParts[2] || 0;
    let outUtc = new Date(Date.UTC(y, m1 - 1, d, H, M, S));
    let warning = "";
    if (autoDst) {
      const dst = evaluateUsDstLocal(y, m1, d, H);
      if (dst.isAmbiguous) {
        warning = "Note: 1:00–1:59 AM on the first Sunday in November occurs twice. Assuming EDT and subtracting 1 hour for Standard Time.";
      } else if (dst.isSkipped) {
        warning = "Note: 2:00–2:59 AM is skipped during Spring Forward. Converting as 1 hour earlier ST.";
      }
      if (dst.isDst) outUtc = new Date(Date.UTC(y, m1 - 1, d, H - 1, M, S));
    }
    const isoW = outUtc.getUTCDay() === 0 ? 7 : outUtc.getUTCDay();
    const cmd = `T${outUtc.getUTCFullYear()}-${pad2(outUtc.getUTCMonth() + 1)}-${pad2(outUtc.getUTCDate())} ` +
                `${pad2(outUtc.getUTCHours())}:${pad2(outUtc.getUTCMinutes())}:${pad2(outUtc.getUTCSeconds())} ${isoW}`;
    return { cmd, warning };
  }

  window.TimeUtils = {
    pad2,
    WEEKDAYS,
    MONTHS,
    timeToWords,
    ordinal,
    format12Hour,
    timeNowStamp,
    isLocalDstActive,
    getShortTzName,
    buildSyncNowCommand,
    nthSundayOfMonth,
    evaluateUsDstLocal,
    computeCustomCommand,
  };
})();