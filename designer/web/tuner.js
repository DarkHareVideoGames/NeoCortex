import {reading, sim} from './simulation.js';

const clamp = (x, a, b) => Math.min(b, Math.max(a, x));
const TAU = 2 * Math.PI;
let last = performance.now(), note = '';
export function tickTuner(now) {
  const dt = now - last;
  last = now;
  const sample = reading('tuner.note',0,'Tuner');
  if (!sample.present) { note = ''; sim.visualCents = 0; return; }
  if (note !== sample.text) { note = sample.text; sim.visualCents = sim.cents; }
  else sim.visualCents += (sim.cents - sim.visualCents) * (sim.smoothing ? dt/(dt+sim.smoothing*18) : 1);
  if (!sample.active && dt < 200)
    sim.strobePhase = ((sim.strobePhase + dt * sim.cents * sim.speed * (sim.layoutRate ?? 100) * .00000002) % 1 + 1) % 1;
}

export function paintMeter(ctx, e, screen, style) {
  const {w,h,type} = e;
  const stroke = e.stroke ?? 3, segments = e.segments ?? 32, gap = e.gap ?? 32, scale = e.scale ?? 50;
  const readingValid = Boolean(e.binding && reading('tuner.valid',0,screen).active);
  const position = clamp(sim.visualCents,-scale,scale) / scale;
  const accent = style.color, rule = style.border ?? '#383838';
  const line = (x,y,x2,y2,ink,width=1) => {
    ctx.strokeStyle = ink;
    ctx.lineWidth = width;
    ctx.beginPath(); ctx.moveTo(x+.5,y+.5); ctx.lineTo(x2+.5,y2+.5); ctx.stroke();
  };
  if (type === 'Needle') {
    const center = h>>1, span = Math.max(0,w-2*stroke-1), steps = segments+segments%2;
    line(stroke,center,stroke+span,center,rule);
    for (let i=0;i<=steps;i++) {
      const hh = Math.max(1, Math.floor(h * (i===steps/2 ? .75 : i%2 ? .25 : .5)));
      const x = stroke + Math.floor(span*i/steps), y = center-(hh>>1);
      line(x,y,x,y+hh,style.active && i===steps/2 ? accent : rule);
    }
    if (e.triangles !== false && h >= 15) {
      ctx.fillStyle = style.active ? accent : '#777777';
      for (const dir of [-1,1]) {
        ctx.beginPath(); ctx.moveTo(w/2+dir*11,2); ctx.lineTo(w/2+dir*3,2);
        ctx.lineTo(w/2+dir*5,8); ctx.fill();
      }
    }
    if (readingValid) {
      const x = stroke + Math.floor((position+1)*span/2);
      ctx.fillStyle = accent; ctx.fillRect(x-(stroke>>1),h/5,stroke,Math.max(1,h*.6));
    }
    return;
  }
  const rings = type === 'Strobe', edge = Math.max(2,Math.min(w/2-4,rings?h/2-4:h-4));
  const y = rings ? h/2 : h-1, sweep = rings ? TAU : Math.PI;
  for (let ring=0;ring<(rings?2:1);ring++) {
    const radius = Math.max(1,edge-ring*(stroke+4));
    const offset = rings && readingValid ? sim.strobePhase*TAU*(ring?-1:1) : 0;
    for (let i=0;i<segments;i++) {
      const start = sweep*i/segments+offset, end = start+sweep*(100-gap)/(100*segments);
      const ink = rings && readingValid && (style.active || (i+ring)%3) ? accent : rule;
      for (let t=0;t<Math.min(stroke,radius);t++) {
        const r = radius-t;
        line(w/2+r*Math.cos(start),y-r*Math.sin(start),w/2+r*Math.cos(end),y-r*Math.sin(end),ink);
      }
    }
  }
  if (!rings && readingValid) {
    const a = (1-position)*Math.PI/2, r=edge-4;
    ctx.fillStyle = accent;
    ctx.beginPath(); ctx.arc(w/2+r*Math.cos(a),y-r*Math.sin(a),stroke,0,TAU); ctx.fill();
  }
}

export function paintDigits(ctx, e, text, color) {
  const h=e.h, w=Math.min((e.w>>1)-3,Math.floor(h*5/8)), t=Math.min(e.stroke??3,Math.floor(h/5));
  if (w<4 || h<8) return;
  const sharp=text[1]==='#'||text[1]==='♯', blank=text[0]==='-';
  const x = (e.w - (blank ? w*2+4 : sharp ? w+Math.floor(w/2)+5 : w))>>1;
  ctx.fillStyle=color;
  const masks=[119,124,57,94,121,113,125];
  const digit=(p,m)=>{
    const y=h>>1;
    [[p+t,0,w-2*t,t],[p+w-t,t,t,y-t],[p+w-t,y,t,y-t],[p+t,h-t,w-2*t,t],
      [p,y,t,y-t],[p,t,t,y-t],[p+t,y-(t>>1),w-2*t,t]].forEach((a,i)=>{ if(m&(1<<i))ctx.fillRect(...a); });
  };
  if(blank) { digit(x,64); digit(x+w+4,64); }
  else if(text) digit(x,masks[text.charCodeAt(0)-65]??0);
  if(sharp) {
    const sx=x+w+5, top=h/6;
    [[sx+4,top,t,h*2/3],[sx+w/2-4-t,top,t,h*2/3],[sx,top+h/5,w/2,t],[sx,top+h*2/5,w/2,t]]
      .forEach(a=>ctx.fillRect(...a));
  }
}
