const slots = ['PRE1', 'PRE2', 'CAP', 'CAB', 'POST1', 'POST2', 'POST3'];
const models = ['Compressor', 'Overdrive', 'Brit 800', 'Vintage 4×12', 'Chorus', 'Delay', 'Hall Reverb'];
const modelArt = ['compressor','overdrive','cap','cab','chorus','delay','reverb'];
export const footLabels = ['FS I-A','FS I-B','FS II-A','FS II-B'];
export const tunerColors = [['#dedede','#ffffff','#e8cc42','#9cbaff'],['#80cc90','#00ff00','#7bffff','#ffdd42'],['#be2828','#ff2828','#ff6421','#a35dff']];
const shortFamilies = ['COMP','DRIVE','','','CHORUS','DELAY','REVERB'];
const initialActive = [true, false, true, true, false, true, false];
const presetNames = ['Studio Clean', 'Glass Chorus', 'Velvet Drive', 'Ambient Bloom',
  'Warm Crunch', 'Night Lead', 'Tape Echo', 'Midnight Drive', 'Ocean Reverb'];
const number = n => String(n).padStart(2, '0');
const name = n => presetNames[n - 1] ?? `Preset ${number(n)}`;
const limit = (n, min, max) => Math.min(max, Math.max(min, n));

export const notes = ['A', 'A#', 'B', 'C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#'];
export const effects = slots.map((slot, i) => `${slot} · ${models[i]}`);
export const sim = {
  preset: 8, note: 'A', cents: 0, signal: true, connected: true, dirty: false,
  locked: false, effect: 0, active: [...initialActive], empty: Array(7).fill(false),
  footswitch: 0, assigned: [8,2,6,9], fourPreset: true, footTarget: -1,
  tunerOpen: false, manualCentered: false, tunerMode: 0, flags: 15, smoothing: 0, speed: 5,
  tolerance: 2, timeout: 750, colors: [0,0,0], visualCents: 0, strobePhase: 0, parameterKinds: [0,0,0,1,2,0],
  capture: 'Brit 800', ir: 'Vintage 4×12', saveState: 'auto', renameOptions: false, saveReturn: 'Performance',
  values: [0.62, 0.46, 0.28, 0.33, 1, 0.76], parameterPage: 0, muted: false, frequency: 440,
  brightness: 85, firstPreset: 6, firstDevice: 0, browserReturn: 'Performance',
  saved: true, scanning: false, auto: true, release: false, selected: 0, alias: '',
  message: '', draft: '', confirm: '', target: 8, calibrate: 0, copy: false
};

export function reading(key, i, screen) {
  const valid = sim.signal && sim.connected;
  const centered = valid && (sim.manualCentered || Math.abs(sim.cents) <= sim.tolerance);
  const deviceName = sim.alias || 'Nano Cortex';
  const listNumber = sim.firstPreset + i + 1;
  const param = sim.parameterPage * 6 + i;
  const device = sim.firstDevice + i;
  const ok = active => ({text: '', number: 0, active, present: true});
  const data = (text, value = 0, active = false, present = true) => ({text, number: value, active, present});
  switch (key) {
    case 'preset.name': return data(name(sim.preset));
    case 'preset.number': return data(number(sim.preset), sim.preset, true);
    case 'preset.bank': return data('2', 2, true);
    case 'preset.footswitch': return data(!sim.connected || sim.footswitch < 0 ? '' : footLabels[sim.footswitch]);
    case 'footswitch.label': return data(footLabels[i]);
    case 'footswitch.target': return data(footLabels[sim.footTarget] ?? '');
    case 'footswitch.mode': return data(!sim.connected ? 'MODO INDISPONIVEL' : (sim.fourPreset ? '4' : '2') + '-PRESET MODE');
    case 'footswitch.enabled': return ok(sim.connected && !sim.locked && (sim.fourPreset || i % 2 === 0));
    case 'footswitch.number': return data(sim.connected ? number(sim.assigned[i]) : '--');
    case 'footswitch.name': return data(sim.connected ? name(sim.assigned[i]) : '');
    case 'footswitch.active': return ok(sim.connected && i === sim.footswitch);
    case 'preset.list.assigned': return ok(sim.footTarget >= 0 && listNumber === sim.assigned[sim.footTarget]);
    case 'preset.list.assignments': {
      const match = footLabels.filter((s,j) => sim.connected && sim.assigned[j] === listNumber).map(s => s.slice(3)).join(' ');
      return data(match,0,Boolean(match));
    }
    case 'project.save_icon': case 'project.save_visible': return ok(sim.dirty || sim.saveState !== 'auto');
    case 'project.save_options': return ok(sim.saveState === 'error' || sim.dirty && sim.saveState === 'auto');
    case 'project.rename_options': return ok(sim.renameOptions);
    case 'effect.art': return data(sim.empty[i] ? 'empty' : valid || sim.connected ? modelArt[i] : 'generic');
    case 'effect.caption': return data(sim.empty[i] || !sim.connected ? '' : shortFamilies[i]);
    case 'effect.editor.slot': return data(slots[sim.effect]);
    case 'effect.editor.active': return ok(sim.active[sim.effect]);
    case 'effect.editor.kind': return ok(i === (sim.effect === 2 ? 1 : sim.effect === 3 ? 2 : 0));
    case 'effect.editor.fx': return ok(true);
    case 'effect.editor.art': return data(sim.effect === 2 ? 'amp' : sim.effect === 3 ? 'cab' : 'generic');
    case 'effect.parameter.rotary': return ok(sim.parameterKinds[i] === 0);
    case 'effect.parameter.choice': return ok(sim.parameterKinds[i] > 0);
    case 'effect.parameter.boolean': return ok(sim.parameterKinds[i] === 2 && sim.values[i] >= 0.5);
    case 'system.status': return data('NeoCortex v0.4 · ESP32');
    case 'effect.capture': return data(sim.connected ? sim.capture : '');
    case 'effect.ir': return data(sim.connected ? sim.ir : '');
    case 'selection.name':
      return data(['EMPTY', models[sim.effect], 'Variant A', 'Variant B', 'Variant C'][i]);
    case 'selection.available': return ok(true);
    case 'preset.known': case 'preset.named': return ok(true);
    case 'preset.ready': case 'view.unlocked': return ok(sim.connected && !sim.locked);
    case 'preset.list.name': return data(name(listNumber));
    case 'preset.list.number': return data(number(listNumber), listNumber, true);
    case 'preset.list.selected': return ok(listNumber === sim.preset);
    case 'project.modified': return ok(sim.dirty);
    case 'tuner.note': return data(valid ? sim.note : '--', 0, centered, valid);
    case 'tuner.state': return data(!valid ? 'SEM SINAL' : centered ? 'IN TUNE' : sim.cents < 0 ? 'FLAT' : 'SHARP', 0, centered);
    case 'tuner.shows': return ok(Boolean(sim.flags & (1 << i)));
    case 'tuner.mode': return ok(sim.tunerMode === i);
    case 'tuner.pref': {
      const flags = ['CENTS','REF','MUTE/LIVE','ESTADO'];
      return data(i < 7 ? `${flags[i-3]} ${sim.flags & (1<<(i-3)) ? 'ON' : 'OFF'}` :
        [`Smooth ${sim.smoothing}`,`Strobe ${sim.speed}`,`Visual ${sim.tolerance.toFixed(1)} ct`,`Timeout ${sim.timeout} ms`,
          'COR NOTA','COR AFINADO','COR DESVIO',sim.muted ? 'NANO MUTE' : 'NANO LIVE',`NANO ${sim.frequency} Hz`][i-7]);
    }
    case 'tuner.cents': return data(valid ? `${sim.cents >= 0 ? '+' : ''}${sim.cents.toFixed(1)} ct` : '',
      valid ? sim.cents : 0, centered, valid);
    case 'tuner.frequency': return data(sim.connected ? `${sim.frequency} Hz` : 'REF -- Hz', sim.frequency, sim.connected);
    case 'tuner.valid': return data(valid ? 'ON' : 'OFF', 0, valid);
    case 'tuner.centered': return data(centered ? 'ON' : 'OFF', sim.cents, centered, valid);
    case 'tuner.muted': return data(sim.connected ? (sim.muted ? 'MUTE' : 'LIVE') : 'MUTE --', 0, sim.muted);
    case 'bluetooth.connected': return data(sim.connected ? 'ON' : 'OFF', 0, sim.connected);
    case 'bluetooth.status': return data(sim.connected ? 'LIGADO' : 'DESLIGADO', 0, sim.connected);
    case 'bluetooth.device_name': return data(sim.saved ? deviceName : '');
    case 'bluetooth.headline': return data(sim.saved ? `${deviceName} 02:10:20:30:40:50 BOND` : 'Nano: prima EXIT + CAPTURE para emparelhar');
    case 'bluetooth.message': return data(sim.scanning ? 'A procurar Nano Cortex...' : sim.message || (sim.connected ? 'Ligado' : 'A aguardar ligacao'));
    case 'bluetooth.row.name': return data(device === 0 ? deviceName : device === 1 ? 'Nano Cortex (ensaio)' : '');
    case 'bluetooth.row.meta': return data(device < 2 ? `02:10:20:30:40:5${device}   -${55 + device * 12} dBm` : '');
    case 'bluetooth.row.selected': return ok(device === sim.selected);
    case 'bluetooth.row.associated': return ok(sim.saved && device === 0);
    case 'bluetooth.row.present': return ok(device < 2);
    case 'bluetooth.scan': return data(sim.scanning ? 'A PROCURAR' : 'SCAN', 0, sim.scanning && !sim.release);
    case 'bluetooth.connectable': return ok(!sim.release && !sim.connected);
    case 'bluetooth.disconnectable': return ok(sim.connected || sim.scanning);
    case 'bluetooth.auto': return data(sim.auto ? 'AUTO ON' : 'AUTO OFF', 0, sim.auto);
    case 'bluetooth.release': return data(sim.release ? 'RESUME BLE' : 'RELEASE BLE', 0, sim.release);
    case 'bluetooth.saved': return ok(sim.saved);
    case 'effect.active': return data(sim.active[i] ? 'ON' : 'OFF', 0, Boolean(sim.connected && sim.active[i] && !sim.empty[i]));
    case 'effect.off': return ok(sim.connected && !sim.active[i] && !sim.empty[i]);
    case 'effect.name': return data(models[i]);
    case 'effect.slot': return data(slots[i]);
    case 'effect.status': return data(!sim.connected ? '?' : sim.empty[i] ? 'VAZIO' : sim.active[i] ? 'ON' : 'OFF', 0, Boolean(sim.connected && sim.active[i] && !sim.empty[i]));
    case 'effect.parameter.name': return data(['Gain', 'Level', 'Mix', 'Type', 'Sync', 'Treble','Decay','Mix','Bass','Mid','Direction','Tone'][param] ?? '');
    case 'effect.parameter.value':
      return data(sim.parameterKinds[i] === 2 ? (sim.values[i] >= .5 ? 'ON' : 'OFF') :
        sim.parameterKinds[i] === 1 ? ['Warm','Modern','Classic'][Math.round(sim.values[i]*2)] :
        `${Math.round(sim.values[i] * 100)}%`, sim.values[i]);
    case 'effect.parameter.position': return data('', sim.values[i]);
    case 'effect.parameter.present': case 'effect.parameter.more': return ok(true);
    case 'view.heading': return data(screen === 'Parameters' ? (sim.effect === 2 ? sim.capture : sim.effect === 3 ? sim.ir : models[sim.effect]) : `${number(sim.target)}  ${name(sim.target)}`);
    case 'view.message': return data(sim.message);
    case 'view.pending_name': return data(sim.draft);
    case 'view.confirm_title': return data(sim.confirm);
    case 'view.locked': return data(sim.locked ? 'STAGE LOCK ON' : 'STAGE LOCK OFF', 0, sim.locked);
    case 'view.brightness': return data('', sim.brightness / 100);
    case 'view.calibration_step': return ok(sim.calibrate === i);
    default: return ok(false);
  }
}

export function shown(e, screen) {
  return e.visible !== false && (!e.condition || reading(e.condition, e.index ?? 0, screen).active) &&
    (!e.unless || !reading(e.unless, e.index ?? 0, screen).active);
}

export function enabled(e, screen) {
  return !e.enabled || reading(e.enabled, e.index ?? 0, screen).active;
}

const destinations = ['Browser', 'Signal', 'Settings', 'Bluetooth', 'Performance', 'Save', 'Menu', 'Save', 'Footswitches', 'TunerSettings', 'DisplaySettings', 'SystemSettings', 'Calibrate', 'PerformanceSettings', 'PowerSettings'];
export const trackActions = new Set(['parameter.adjust', 'settings.brightness']);

export function invoke(e, screen, relative, held = 0) {
  const i = e.arg ?? 0;
  let next = screen;
  const isReady = sim.connected && !sim.locked;
  const load = target => {
    if (!isReady || target === sim.preset) return;
    if (sim.dirty) {
      sim.target = target;
      sim.confirm = 'CONFIRMAR MUDANCA';
      sim.message = 'Descartar as alteracoes do preset atual?';
      next = 'Confirm';
    } else {
      sim.preset = target;
      next = 'Performance';
    }
  };
  switch (e.action) {
    case 'screen.navigate':
      if (i === 0) {
        sim.browserReturn = screen;
        sim.firstPreset = limit(sim.preset - 3, 0, 59);
      }
      if (i === 5 || i === 7) { sim.renameOptions = i === 7; sim.saveReturn = screen; }
      next = destinations[i] ?? screen;
      sim.message = '';
      break;
    case 'preset.header_swipe': load(relative < 0 ? sim.preset % 64 + 1 : (sim.preset + 62) % 64 + 1); break;
    case 'preset.previous': load((sim.preset + 62) % 64 + 1); break;
    case 'preset.next': load(sim.preset % 64 + 1); break;
    case 'footswitch.choose':
      sim.footTarget = i;
      sim.firstPreset = limit(sim.assigned[i]-3,0,59);
      sim.browserReturn = 'Footswitches'; next = 'Browser'; break;
    case 'preset.choose':
      if (sim.footTarget >= 0) {
        sim.target = sim.firstPreset + i + 1;
        if (sim.target !== sim.assigned[sim.footTarget]) { sim.confirm = 'CONFIRMAR ATRIBUICAO'; next = 'Confirm'; }
      } else if (sim.copy && isReady) {
        sim.target = sim.firstPreset + i + 1;
        sim.draft = '';
        next = 'Name';
      } else load(sim.firstPreset + i + 1);
      break;
    case 'preset.scroll': sim.firstPreset = limit(sim.firstPreset + (i ? 5 : -5), 0, 59); break;
    case 'preset.swipe': sim.firstPreset = limit(sim.firstPreset + relative, 0, 59); break;
    case 'preset.back': next = sim.browserReturn; sim.copy = false; sim.footTarget = -1; break;
    case 'preset.save': sim.target = sim.preset; sim.confirm = 'CONFIRMAR SUBSTITUICAO'; sim.message = ''; next = 'Confirm'; break;
    case 'preset.copy': sim.copy = true; sim.browserReturn = 'Save'; next = 'Browser'; break;
    case 'preset.rename': sim.target = sim.preset; sim.draft = ''; next = 'Name'; break;
    case 'preset.cancel': sim.copy = false; next = sim.saveReturn; break;
    case 'preset.discard': sim.confirm = 'CONFIRMAR RESTAURO'; next = 'Confirm'; break;
    case 'tuner.open': if (isReady) { sim.muted = false; next = 'Tuner'; } break;
    case 'tuner.close': if (isReady) next = 'Performance'; break;
    case 'tuner.mute': if (isReady) sim.muted = !sim.muted; break;
    case 'tuner.reference': if (isReady) sim.frequency = limit(sim.frequency + (held >= 500 ? -1 : 1), 400, 480); break;
    case 'effect.edit':
      if (isReady) { sim.effect = i; next = sim.empty[i] ? 'Selection' : 'Parameters'; }
      break;
    case 'effect.select': if (isReady) next = 'Selection'; break;
    case 'selection.back': next = 'Performance'; break;
    case 'selection.choose':
      if (isReady) { sim.empty[sim.effect] = i === 0; sim.dirty = true; next = 'Performance'; }
      break;
    case 'effect.toggle':
      if (isReady) {
        sim.effect = i;
        if (screen === 'Signal' && held >= 500 && sim.active[i]) next = 'Parameters';
        else if (sim.empty[i]) next = 'Selection';
        else { sim.active[i] = !sim.active[i]; sim.dirty = sim.active.some((a,n) => a !== initialActive[n]); }
      }
      break;
    case 'effect.editor.toggle': if (isReady) { sim.active[sim.effect] = !sim.active[sim.effect]; sim.dirty = true; } break;
    case 'parameter.step':
      if (isReady) {
        const last = sim.parameterKinds[i] === 2 ? 1 : 2;
        sim.values[i] = ((Math.round(sim.values[i]*last) + (relative < .5 ? -1 : 1) + last+1) % (last+1))/last;
        sim.dirty = true;
      }
      break;
    case 'tuner.option':
      if (i < 3) sim.tunerMode = i;
      else if (i < 7) sim.flags ^= 1 << (i-3);
      else if (i === 7) sim.smoothing = (sim.smoothing+1)%6;
      else if (i === 8) sim.speed = sim.speed%10+1;
      else if (i === 9) sim.tolerance = sim.tolerance >= 5 ? .5 : sim.tolerance + .5;
      else if (i === 10) sim.timeout = sim.timeout >= 1500 ? 250 : sim.timeout + 250;
      else if (i < 14) sim.colors[i-11] = (sim.colors[i-11]+1)%4;
      else if (i === 14 && sim.tunerOpen && isReady) sim.muted = !sim.muted;
      else if (i === 15 && sim.tunerOpen && isReady) sim.frequency = limit(sim.frequency+(held>=500?-1:1),400,480);
      break;
    case 'parameter.adjust': if (isReady) { sim.values[i] = relative; sim.dirty = true; } break;
    case 'parameter.back': next = 'Signal'; break;
    case 'parameter.revert': sim.values = [0.62, 0.46, 0.28, 0.33, 1, 0.76]; break;
    case 'parameter.more': sim.parameterPage = 1 - sim.parameterPage; break;
    case 'parameter.save': next = 'Save'; break;
    case 'settings.lock': if (!sim.locked || held >= 800) sim.locked = !sim.locked; break;
    case 'settings.calibrate': sim.calibrate = 0; next = 'Calibrate'; break;
    case 'settings.brightness': sim.brightness = limit(Math.floor(100 * relative), 10, 100); break;
    case 'settings.diagnostics': sim.message = 'BLE RX simulado'; break;
    case 'bluetooth.scan': sim.firstDevice = 0; sim.scanning = !sim.scanning; break;
    case 'bluetooth.connect': sim.connected = true; sim.saved = true; sim.scanning = false; break;
    case 'bluetooth.disconnect': sim.connected = false; sim.scanning = false; break;
    case 'bluetooth.auto': sim.auto = !sim.auto; break;
    case 'bluetooth.release': sim.release = !sim.release; if (sim.release) sim.connected = false; break;
    case 'bluetooth.forget': if (held >= 800) { sim.saved = false; sim.connected = false; } break;
    case 'bluetooth.scroll': sim.firstDevice = 0; break;
    case 'bluetooth.select': sim.selected = sim.firstDevice + i; break;
    case 'bluetooth.back': next = 'Settings'; break;
    case 'bluetooth.alias': next = 'Alias'; sim.draft = sim.alias; break;
    case 'keyboard.key': sim.draft += '1234567890QWERTYUIOP-ASDFGHJKL ZXCVBNM._'[i] || ''; break;
    case 'keyboard.erase': sim.draft = sim.draft.slice(0, -1); break;
    case 'keyboard.cancel': next = screen === 'Alias' ? 'Bluetooth' : 'Save'; break;
    case 'keyboard.continue':
      if (screen === 'Alias') { sim.alias = sim.draft; next = 'Bluetooth'; }
      else if (sim.draft.trim().length >= 4) { sim.confirm = 'CONFIRMAR RENAME'; next = 'Confirm'; }
      else sim.message = '4+ carateres, nome unico, sem espacos nas pontas';
      break;
    case 'confirm.cancel': next = sim.footTarget >= 0 ? 'Browser' : sim.confirm === 'CONFIRMAR MUDANCA' ? 'Performance' : 'Save'; sim.copy = false; break;
    case 'confirm.accept':
      if (sim.footTarget >= 0) {
        if (isReady && !sim.dirty) sim.assigned[sim.footTarget] = sim.target;
        sim.footTarget = -1; next = 'Footswitches'; break;
      }
      if (sim.confirm === 'CONFIRMAR MUDANCA') sim.preset = sim.target;
      if (sim.confirm === 'CONFIRMAR RESTAURO') { sim.active = [...initialActive]; sim.empty.fill(false); }
      if (sim.confirm === 'CONFIRMAR SUBSTITUICAO' && !sim.copy) {
        sim.saveState = 'saved';
        sim.savedAt = performance.now();
      }
      sim.dirty = false;
      sim.copy = false;
      next = 'Performance';
      break;
  }
  if (next === 'Save') sim.target = sim.preset;
  return next;
}
