(() => {
  "use strict";

  const EPD_COLORS = {
    white: "#ECEAE2",
    black: "#1F1C18",
    red:   "#9E352D",
    gray:  "#7d7a74",
  };

  function fontFindGlyph(cp) {
    return window.FONT_CREEP2.GLYPHS[cp] || window.FONT_CREEP2.GLYPHS[0x20];
  }

  function drawGlyphScaled(ctx, x, yTop, cp, scale, color) {
    const [offset, width, height, xOffset, ascent, xAdvance] = fontFindGlyph(cp);
    const stride = Math.ceil(width / 8);
    const baselineY = yTop + window.FONT_CREEP2.ASCENT * scale;
    const bitmaps = window.FONT_CREEP2.BITMAPS;

    ctx.fillStyle = color;
    for (let row = 0; row < height; row++) {
      const rowIdx = offset + row * stride;
      for (let col = 0; col < width; col++) {
        if (bitmaps[rowIdx + (col >> 3)] & (0x80 >> (col & 7))) {
          const px = x + (xOffset + col) * scale;
          const py = baselineY - (ascent - row) * scale;
          ctx.fillRect(px, py, scale, scale);
        }
      }
    }
    return xAdvance * scale;
  }

  function drawTextScaled(ctx, x, y, text, scale, color) {
    let cx = x, cy = y;
    for (const ch of text) {
      const cp = ch.codePointAt(0);
      if (cp === 10) { // '\n'
        cx = x;
        cy += window.FONT_CREEP2.LINE_HEIGHT * scale;
        continue;
      }
      cx += drawGlyphScaled(ctx, cx, cy, cp, scale, color);
    }
  }

  function measureTextPx(text, scale = 1) {
    let w = 0;
    for (const ch of text) {
      w += fontFindGlyph(ch.codePointAt(0))[5] * scale;
    }
    return w;
  }

  function epdQuoteFits(text, maxW, maxLines, measureFn) {
    let cx = 0;
    let line = 0;
    let idx = 0;
    const spW = measureFn(" ");

    while (idx < text.length) {
      let wordEnd = idx;
      while (wordEnd < text.length && text[wordEnd] !== " " && text[wordEnd] !== "\n") {
        wordEnd++;
      }
      const wordW = measureFn(text.slice(idx, wordEnd));

      if (cx > 0 && cx + wordW > maxW) {
        cx = 0;
        line++;
        if (line >= maxLines) return false;
      }

      cx += wordW;
      idx = wordEnd;

      if (text[idx] === " ") {
        if (cx + spW <= maxW) cx += spW;
        idx++;
      } else if (text[idx] === "\n") {
        cx = 0;
        line++;
        idx++;
        if (line >= maxLines && idx < text.length) return false;
      }
    }
    return true;
  }

  function epdDropFirstWord(s) {
    let i = 0;
    while (i < s.length && (s[i] === " " || s[i] === "\n")) i++;
    while (i < s.length && s[i] !== " " && s[i] !== "\n") i++;
    while (i < s.length && (s[i] === " " || s[i] === "\n")) i++;
    return s.slice(i);
  }

  function epdDropLastWord(s) {
    let len = s.length;
    while (len > 0 && (s[len - 1] === " " || s[len - 1] === "\n")) len--;
    while (len > 0 && s[len - 1] !== " " && s[len - 1] !== "\n") len--;
    while (len > 0 && (s[len - 1] === " " || s[len - 1] === "\n")) len--;
    return s.slice(0, len);
  }

  function formatQuoteForEpd(first, timeCase, last, maxW, maxLines, measureFn) {
    let fStr = first || "";
    const highlight = timeCase || "";
    let lStr = last || "";
    let trimFront = false;
    let trimBack = false;

    while (true) {
      const before = `"${trimFront ? "..." : ""}${fStr}`;
      const after = `${lStr}${trimBack ? "..." : ""}"`;
      const full = before + highlight + after;

      if (epdQuoteFits(full, maxW, maxLines, measureFn)) {
        return { before, highlight, after };
      }

      if (fStr.length === 0 && lStr.length === 0) {
        return { before, highlight, after };
      }

      if (fStr.length >= lStr.length && fStr.length > 0) {
        fStr = epdDropFirstWord(fStr);
        trimFront = true;
      } else if (lStr.length > 0) {
        lStr = epdDropLastWord(lStr);
        trimBack = true;
      }
    }
  }

  function drawBatteryIcon(ctx, x, y, pct, charging = false, accentColor = EPD_COLORS.red) {
    const clamped = pct != null ? Math.max(0, Math.min(100, pct)) : 0;
    let level = 0;
    if (clamped >= 88) level = 4;
    else if (clamped >= 63) level = 3;
    else if (clamped >= 38) level = 2;
    else if (clamped >= 13) level = 1;

    const tile = window.BATTERY_TILES[level + (charging ? 5 : 0)];
    for (let row = 0; row < window.BATTERY_TILE_H; row++) {
      const line = tile[row];
      for (let col = 0; col < window.BATTERY_TILE_W; col++) {
        const px = line[col];
        if (px === "0") continue; // leave paper white
        ctx.fillStyle = px === "2" ? accentColor : EPD_COLORS.black;
        ctx.fillRect(x + col, y + row, 1, 1);
      }
    }
  }

  function renderEpdCanvas(canvas, { first, timeCase, last, title, 
                                    author, headerLeft, tempF, battPct, 
                                    charging, alarmStr, alarmOn, 
                                    displayMode = "BWR", birthdayMsg = "" }) {
    if (!canvas || !window.FONT_CREEP2 || !window.BATTERY_TILES) return;
    const ctx = canvas.getContext("2d");
    ctx.save();
    ctx.setTransform(2, 0, 0, 2, 0, 0); // maps 400x300 coordinates to 800x600 buffer
    const accent = (displayMode === "BW") ? EPD_COLORS.gray : EPD_COLORS.red;

    // Clear to e-ink paper white
    ctx.fillStyle = EPD_COLORS.white;
    ctx.fillRect(0, 0, 400, 300);

    // Header left: full date, no time (y = 40, scale = 1)
    drawTextScaled(ctx, 30, 40, headerLeft, 1, EPD_COLORS.black);

    // Header right: temp + battery icon + pct, right-aligned to x = 370
    let rx = 370;
    if (battPct != null) {
      const pctNum = `${Math.round(battPct)}`;
      const pctUnit = "%";
      const numW = measureTextPx(pctNum, 1);
      const unitW = measureTextPx(pctUnit, 1);
      rx -= numW + unitW;
      const pctColor = battPct <= 20 ? accent : EPD_COLORS.black;
      drawTextScaled(ctx, rx, 40, pctNum, 1, pctColor);
      drawTextScaled(ctx, rx + numW, 40, pctUnit, 1, EPD_COLORS.black);

      rx -= 4 + window.BATTERY_TILE_W;
      drawBatteryIcon(ctx, rx, 40, battPct, Boolean(charging), accent);

      rx -= 8;
    }
    if (tempF != null) {
      const tempNum = `${Math.round(tempF)}`;
      const tempUnit = "°F";
      const numW = measureTextPx(tempNum, 1);
      const unitW = measureTextPx(tempUnit, 1);
      rx -= numW + unitW;
      drawTextScaled(ctx, rx, 40, tempNum, 1, accent);
      drawTextScaled(ctx, rx + numW, 40, tempUnit, 1, EPD_COLORS.black);
    }

    // Draw Birthday Message if applicable
    if (birthdayMsg) {
      const bdayY = 40 + (window.FONT_CREEP2.LINE_HEIGHT || 16);
      drawTextScaled(ctx, 30, bdayY, birthdayMsg, 1, accent);
    }

    // Quote (x = 30, y = 80, max_w = 340, max_lines = 7, scale = 2)
    const q = formatQuoteForEpd(first, timeCase, last, 340, 7, (s) => measureTextPx(s, 2));
    const full = q.before + q.highlight + q.after;
    const accentStart = q.before.length;
    const accentEnd = accentStart + q.highlight.length;

    let cx = 30, cy = 80, line = 0, idx = 0;
    const spW = fontFindGlyph(0x20)[5] * 2;

    while (idx < full.length && line < 7) {
      let wordEnd = idx;
      while (wordEnd < full.length && full[wordEnd] !== " " && full[wordEnd] !== "\n") {
        wordEnd++;
      }
      const wordW = measureTextPx(full.slice(idx, wordEnd), 2);
      if (cx > 30 && cx + wordW > 370) {
        cx = 30;
        cy += window.FONT_CREEP2.LINE_HEIGHT * 2;
        line++;
        if (line >= 7) break;
      }

      while (idx < wordEnd) {
        const color = (idx >= accentStart && idx < accentEnd) ? accent : EPD_COLORS.black;
        const cp = full.codePointAt(idx);
        cx += drawGlyphScaled(ctx, cx, cy, cp, 2, color);
        idx += cp > 0xFFFF ? 2 : 1;
      }

      if (full[idx] === " ") {
        if (cx + spW <= 370) cx += spW;
        idx++;
      } else if (full[idx] === "\n") {
        cx = 30;
        cy += window.FONT_CREEP2.LINE_HEIGHT * 2;
        line++;
        idx++;
      }
    }

    // Footer (title y = 255, author y = 270)
    drawTextScaled(ctx, 30, 255, title, 1, EPD_COLORS.black);
    drawTextScaled(ctx, 30, 270, author, 1, EPD_COLORS.black);
    const alarmW = measureTextPx(alarmStr, 1);
    drawTextScaled(ctx, 370 - alarmW, 270, alarmStr, 1, alarmOn ? accent : EPD_COLORS.black);
  }

  window.EpdRenderer = {
    EPD_COLORS,
    renderEpdCanvas,
  };
  
  ctx.restore();

})();