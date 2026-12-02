import {reading, enabled, sim, tunerColors} from './simulation.js';
import {paintDigits, paintMeter} from './tuner.js';

const palette = {
  clear: '#080808', panel: '#202020', rule: '#353535', text: '#dedede', quiet: '#777777'
};
const fold = 'AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty';
const glyphs = s => [...s].map(c => {
  const i = c.codePointAt(0);
  if (i >= 32 && i < 127) return c;
  if (i === 0x266f || i === 0x266d) return i === 0x266f ? '#' : 'b';
  if (i >= 0xc0 && i < 0x100) return fold[i - 0xc0];
  return '?';
});
const limit = (n, min, max) => Math.min(max, Math.max(min, n));

export const fonts = await fetch('/fonts.json').then(r => r.json()).catch(() => ({}));

function label(ctx, text, rect, color, e = {}) {
  const [x, y, w, h] = rect;
  if (!text || w < 1 || h < 1) return;
  const font = e.font || 'Classic';
  const face = fonts[font];
  let size = e.size || 1;
  let letters = glyphs(text);
  if (font === 'Sans18' && size === 2 && letters.length > 3) size = 1;
  const a = e.align || 'left', v = e.valign || 'top';
  const atX = x + (a === 'center' ? Math.floor(w / 2) : a === 'right' ? w : 0);
  const atY = y + (v === 'center' ? Math.floor(h / 2) : v === 'bottom' ? h : 0);
  ctx.fillStyle = color;
  if (!face) {
    ctx.font = font === 'Classic' ? `${8 * size}px monospace` : `bold ${Number(font.slice(4)) * 1.35 * size}px Arial`;
    ctx.textAlign = a;
    ctx.textBaseline = v === 'center' ? 'middle' : v;
    ctx.fillText(letters.join(''), atX, atY, w);
    return;
  }
  const metrics = c => face.glyphs[c.charCodeAt(0) - 32];
  const textWidth = chars => chars.reduce((total, c, i) => {
    if (font === 'Classic') return total + 6 * size;
    const [, glyphWidth, , advance, offset] = metrics(c);
    return total + size * (i === chars.length - 1 && c !== ' ' ? glyphWidth + offset : advance);
  }, 0);
  if (textWidth(letters) > w) {
    const dots = ['.', '.', '.'];
    while (letters.length && textWidth([...letters, ...dots]) > w) letters.pop();
    letters = textWidth(dots) <= w ? [...letters, ...dots] : [];
  }
  const width = textWidth(letters);
  const height = size * (font === 'Classic' ? 8 : face.ascent + (v === 'bottom' ? face.descent : 0));
  let ox = atX - (a === 'center' ? Math.floor(width / 2) : a === 'right' ? width : 0);
  const oy = atY - (v === 'center' ? Math.floor(height / 2) : v === 'bottom' ? height : 0);
  for (const c of letters) {
    if (font === 'Classic') {
      const start = c.charCodeAt(0) * 5;
      for (let col = 0; col < 5; col++) {
        const bits = face.bytes[start + col];
        for (let row = 0; row < 8; row++) {
          if (bits & (1 << row)) ctx.fillRect(ox + col * size, oy + row * size, size, size);
        }
      }
      ox += 6 * size;
    } else {
      const [start, width, height, advance, gx, gy] = metrics(c);
      for (let row = 0; row < height; row++) {
        for (let col = 0; col < width; col++) {
          const bit = row * width + col;
          if (face.bytes[start + (bit >> 3)] & (128 >> (bit & 7))) {
            ctx.fillRect(ox + (gx + col) * size, oy + (face.ascent + gy + row) * size, size, size);
          }
        }
      }
      ox += advance * size;
    }
  }
}

function box(ctx, rect, bg, border, radius = 0) {
  const [x, y, w, h] = rect;
  const r = Math.min(radius, Math.floor(Math.min(w, h) / 2));
  if (bg) {
    ctx.fillStyle = bg;
    ctx.beginPath();
    ctx.roundRect(x, y, w, h, r);
    ctx.fill();
  }
  if (border) {
    ctx.strokeStyle = border;
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.roundRect(x + 0.5, y + 0.5, Math.max(0, w - 1), Math.max(0, h - 1), Math.max(0, r - 0.5));
    ctx.stroke();
  }
}

function line(ctx, color, ...points) {
  ctx.strokeStyle = color;
  ctx.lineWidth = 1;
  ctx.beginPath();
  points.forEach(([x, y], i) => i ? ctx.lineTo(x + 0.5, y + 0.5) : ctx.moveTo(x + 0.5, y + 0.5));
  ctx.stroke();
}

function circle(ctx, color, border, x, y, radius) {
  const r = Math.max(0, radius) + 0.5;
  ctx.beginPath();
  ctx.arc(x + 0.5, y + 0.5, r, 0, Math.PI * 2);
  if (color) { ctx.fillStyle = color; ctx.fill(); }
  if (border) { ctx.strokeStyle = border; ctx.lineWidth = 1; ctx.stroke(); }
}

const colorCache = document.createElement('canvas');
const blend565 = (color, bg, level) => {
  const values = [color, bg].map(hex => parseInt(hex.slice(1),16));
  const channels = [[16, 5], [8, 6], [0, 5]].map(([shift, bits]) => {
    const a = (values[0] >> shift & 255) >> (8-bits);
    const b = (values[1] >> shift & 255) >> (8-bits);
    const channel = Math.round((a * level + b * (100-level)) / 100);
    return channel << (8-bits) | channel >> (2*bits-8);
  });
  return `rgb(${channels.join(',')})`;
};

function styleOf(e, screen, value, pressed) {
  const style = {
    color: e.color ?? palette.text,
    bg: e.bg ?? (e.type === 'Button' ? palette.panel : undefined),
    border: e.border ?? (e.type === 'Button' ? palette.rule : undefined)
  };
  const i = e.index ?? 0;
  let active = e.tint ? reading(e.tint, i, screen).active : value.active;
  let hasState = e.tint || e.binding || e.enabled;
  const canUse = enabled(e, screen);
  const apply = prefix => {
    for (const [key, capital] of [['color', 'Color'], ['bg', 'Bg'], ['border', 'Border']]) {
      if (e[prefix + capital]) style[key] = e[prefix + capital];
    }
  };
  if (e.tint === 'tuner.centered' || e.binding === 'tuner.centered') {
    active &&= Math.abs(sim.cents) <= 2;
    hasState = !value.present || active;
    if (e.tint === 'tuner.centered') hasState = !(sim.connected && sim.signal) || active;
  }
  if (!canUse) {
    if (e.type === 'Button') Object.assign(style, {color: palette.quiet, border: palette.clear});
    apply('inactive');
  } else if (hasState && e.type !== 'Chain' && e.type !== 'Presets') {
    apply(active ? 'active' : 'inactive');
  }
  if (e.footswitch && sim.connected && sim.footswitch >= 0)
    style.color = sim.footswitch % 2 ? e.purpleColor ?? '#a35ddb' : e.yellowColor ?? '#e8cc42';
  if (e.binding === 'project.save_icon') {
    if (sim.saveState === 'saved') style.color = e.successColor ?? '#80cc90';
    if (sim.saveState === 'error') style.color = e.errorColor ?? '#be2828';
    if (sim.saveState === 'auto' && sim.dirty && e.pulseMs) {
      const phase = Math.floor(performance.now()/50)*50 % e.pulseMs / e.pulseMs;
      const low = e.pulseMin ?? 25, high = e.pulseMax ?? 100;
      style.color = blend565(style.color, style.bg ?? palette.clear,
        Math.round(low + (high-low) * (1-Math.cos(2*Math.PI*phase))/2));
    }
  }
  if (e.binding === 'bluetooth.scan' && sim.scanning && e.pulseMs) {
    const phase = Math.floor(performance.now()/50)*50 % e.pulseMs / e.pulseMs;
    const low = e.pulseMin ?? 25, high = e.pulseMax ?? 100;
    style.color = blend565(style.color, style.bg ?? palette.clear,
      Math.round(low + (high-low) * (1-Math.cos(2*Math.PI*phase))/2));
  }
  const tune = reading('tuner.note',0,screen);
  const [normal,green,red] = sim.colors.map((n,i)=>n ? tunerColors[i][n] : undefined);
  if (e.binding === 'tuner.note') style.color = tune.active ? green ?? e.activeColor ?? '#80cc90' : normal ?? style.color;
  if (e.binding === 'tuner.cents' || e.binding === 'tuner.state')
    style.color = tune.active ? green ?? e.activeColor ?? '#80cc90' : !tune.present ? '#888888' : red ?? e.color ?? '#be2828';
  if (e.binding === 'tuner.muted')
    style.color = !sim.connected ? '#777777' : sim.muted ? '#be2828' : '#dedede';
  if (['Needle','Strobe','Arc'].includes(e.type) && e.binding) {
    active = tune.active;
    style.color = tune.active ? green ?? e.activeColor ?? '#80cc90' : red ?? e.color ?? '#be2828';
  }
  if (e.binding === 'tuner.pref' && i>=11 && i<=13)
    style.color=[normal ?? '#dedede', green ?? '#80cc90', red ?? '#be2828'][i-11];
  if (pressed && canUse) apply('pressed');
  return {...style, active};
}

function rows(ctx, rect, e, screen, style, pressed) {
  const [, , w, h] = rect;
  const i = e.index ?? 0;
  const isPreset = e.type === 'Presets';
  const current = isPreset ? reading(sim.footTarget >= 0 ? 'preset.list.assigned' : 'preset.list.selected', i, screen).active : reading('effect.status', i, screen).active;
  const high = e.activeColor ?? e.color ?? palette.text;
  const low = e.inactiveColor ?? palette.quiet;
  const fg = color => pressed && e.pressedColor ? style.color : color;
  const font = {font: e.font, size: e.size};
  box(ctx, rect, style.bg, undefined, e.radius);
  if (e.type === 'Chain' && e.variant === 'compact') {
    const on = current ? high : reading('effect.status', i, screen).present ? low : style.color;
    box(ctx, [0, 0, w, 1], fg(on));
    const centered = {...font, align: 'center', valign: 'center'};
    label(ctx, reading('effect.slot', i, screen).text, [0, Math.floor(h * 13 / 40) - 4, w, 8], fg(on), centered);
    label(ctx, reading('effect.status', i, screen).text, [0, Math.floor(h * 27 / 40) - 4, w, 8], fg(current ? high : low), centered);
    return;
  }
  box(ctx, [0, 0, Math.min(3, w), h], fg(current ? high : style.border ?? palette.rule));
  const y = Math.floor(h / 2) - 4;
  if (isPreset) {
    label(ctx, reading('preset.list.number', i, screen).text, [9, y + 1, 24, 8], fg(current ? high : low), font);
    label(ctx, reading('preset.list.name', i, screen).text, [33, y + 1, w - (reading('preset.list.assignments',i,screen).active ? 123 : 47), 8], fg(current ? style.color : low), font);
  } else {
    const start = Math.min(62, Math.floor(w / 3)), end = Math.min(27, Math.floor(w / 4));
    label(ctx, reading('effect.slot', i, screen).text, [10, y, start - 10, 8], fg(current ? high : low), font);
    label(ctx, reading('effect.name', i, screen).text, [start, y, w - start - end, 8], fg(current ? style.color : low), font);
    label(ctx, reading('effect.status', i, screen).text, [w - end, y, end - 7, 8], fg(current ? high : low), {...font, align: 'right'});
  }
}

export function paint(ctx, e, screen, image, converted, pressed = false) {
  const {w, h} = e;
  const rect = [0, 0, w, h];
  const value = reading(e.binding, e.index ?? 0, screen);
  const style = styleOf(e, screen, value, pressed);
  const {color, bg, border, active} = style;
  const cx = w >> 1, cy = h >> 1;
  const radius = (Math.min(w, h) - 1) >> 1;
  const progress = limit(value.number, 0, 1);
  ctx.save();
  ctx.beginPath();
  ctx.rect(...rect);
  ctx.clip();
  switch (e.type) {
    case 'Image': case 'Icon':
      box(ctx, rect, bg, undefined, e.radius);
      if (image?.complete && image.naturalWidth) {
        ctx.imageSmoothingEnabled = false;
        const crop = converted ? [0, 0, image.naturalWidth, image.naturalHeight] :
          e.crop ?? [0, 0, image.naturalWidth, image.naturalHeight];
        if (crop[2] > 0 && crop[3] > 0) {
          if (e.maskTint) {
            colorCache.width = w;
            colorCache.height = h;
            const mask = colorCache.getContext('2d');
            mask.imageSmoothingEnabled = false;
            mask.drawImage(image, ...crop, ...rect);
            mask.globalCompositeOperation = 'source-in';
            mask.fillStyle = color;
            mask.fillRect(...rect);
            ctx.drawImage(colorCache, 0, 0);
          } else {
            if (e.dim && reading('effect.off', e.index ?? 0, screen).active) ctx.globalAlpha *= 0.42;
            ctx.drawImage(image, ...crop, ...rect);
            ctx.globalAlpha /= e.dim && reading('effect.off', e.index ?? 0, screen).active ? 0.42 : 1;
          }
        }
      }
      box(ctx, rect, undefined, border, e.radius);
      break;
    case 'Text': case 'Dynamic': case 'Button':
      box(ctx, rect, bg, border, e.radius);
      label(ctx, value.text || e.text || '', rect, color, e);
      break;
    case 'Circle': case 'Led': circle(ctx, bg ?? color, border, cx, cy, radius); break;
    case 'Line': line(ctx, color, [0, 0], [w - 1, h - 1]); break;
    case 'Slider': case 'Progress':
      box(ctx, rect, bg ?? palette.rule, border, e.radius);
      box(ctx, [0, 0, Math.round(progress * (w - Number(e.type === 'Slider'))), h], color, undefined, e.radius);
      break;
    case 'Knob': case 'RotaryKnob': {
      circle(ctx, bg ?? palette.panel, border ?? palette.rule, cx, cy, radius);
      const angle = (Math.round(progress * 270) + 135) * Math.PI / 180;
      line(ctx, color, [cx, cy], [cx + Math.round(Math.cos(angle) * radius), cy + Math.round(Math.sin(angle) * radius)]);
      break;
    }
    case 'Switch':
      box(ctx, rect, bg ?? palette.rule, border, Math.floor(Math.min(w, h) / 2));
      circle(ctx, color, undefined, active ? w - radius - 1 : radius, cy, Math.max(0, radius - 2));
      break;
    case 'Meter': {
      box(ctx, rect, bg);
      const left = Math.min(6, w >> 1), span = Math.max(0, w - 12);
      const mid = Math.floor(h * 25 / 37);
      const rule = border ?? palette.rule;
      box(ctx, [left, mid, span + 1, 1], rule);
      for (let i = 0; i <= 10; i++) {
        const length = Math.max(1, Math.floor(h * (i === 5 ? 13 : i % 5 === 0 ? 9 : 5) / 37));
        box(ctx, [left + Math.floor(span * i / 10), mid - (length >> 1), 1, length], i === 5 ? palette.quiet : rule);
      }
      if (sim.connected && sim.signal) {
        const m = left + Math.round((sim.cents + 50) * span / 100);
        const top = Math.floor(h * 4 / 37), tip = Math.floor(h * 12 / 37);
        ctx.fillStyle = color;
        ctx.beginPath(); ctx.moveTo(m - 5, top); ctx.lineTo(m + 5, top); ctx.lineTo(m, tip); ctx.closePath(); ctx.fill();
        box(ctx, [m, tip + 2, 1, Math.floor(h * 21 / 37)], color);
      }
      break;
    }
    case 'Needle': case 'Strobe': case 'Arc': paintMeter(ctx,e,screen,style); break;
    case 'Digits': paintDigits(ctx,e,value.text,color); break;
    case 'ParameterControl':
      box(ctx,rect,bg,border,3);
      ctx.fillStyle = color;
      for (const direction of [-1,1]) {
        const tip = direction<0?5:w-5;
        ctx.beginPath(); ctx.moveTo(tip,cy); ctx.lineTo(tip-direction*5,cy-3);
        ctx.lineTo(tip-direction*5,cy+3); ctx.fill();
      }
      if (active) circle(ctx,color,undefined,cx,cy,3);
      break;
    case 'Chain': case 'Presets': rows(ctx, rect, e, screen, style, pressed); break;
    default: box(ctx, rect, bg, border, e.radius);
  }
  ctx.restore();
}
