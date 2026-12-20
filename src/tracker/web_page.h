#pragma once
// Phone app page, served at "/". Designed for an iPhone 12 mini (375 x 812 pt, notch and home
// bar handled with safe-area insets) but works on any phone. Polls /api/status every second;
// buttons POST commands to /api/cmd (the same commands as the console).
#include <Arduino.h>

const char WEB_PAGE[] PROGMEM = R"HTMLPAGE(<!DOCTYPE html>
<html lang="en-GB"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="apple-mobile-web-app-capable" content="yes">
<meta name="mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-status-bar-style" content="black-translucent">
<meta name="apple-mobile-web-app-title" content="Telescope">
<meta name="theme-color" content="#0e1030">
<link rel="apple-touch-icon" href="/icon.png">
<title>Gemma's Telescope</title>
<style>
:root{--bg:#0b0d26;--bg2:#171a45;--card:rgba(255,255,255,.06);--line:rgba(255,255,255,.10);--text:#eceaff;--muted:#a5a3cf;
--gold:#ffd666;--pink:#ff7896;--accent:#8f8cff;--good:#7be0b0;--bad:#ff8a8a;--btn:#2a2d6e}
html.red{--bg:#120000;--bg2:#1c0000;--card:rgba(255,40,40,.07);--line:rgba(255,60,60,.16);--text:#ff6b6b;--muted:#b84a4a;
--gold:#ff5c5c;--pink:#ff4d4d;--accent:#ff5252;--good:#ff7070;--bad:#ff9999;--btn:#3a0a0a}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;background:linear-gradient(180deg,var(--bg) 0%,var(--bg2) 100%) fixed;color:var(--text);min-height:100%}
body{font:16px/1.4 -apple-system,system-ui,sans-serif;padding:calc(env(safe-area-inset-top) + 8px) 16px calc(env(safe-area-inset-bottom) + 84px);
-webkit-user-select:none;user-select:none;-webkit-touch-callout:none;touch-action:manipulation}
header{display:flex;align-items:center;gap:8px;height:44px}
header h1{font-size:19px;margin:0;flex:1;font-weight:650;letter-spacing:.2px}
header h1 small{color:var(--pink);font-size:15px}
.dot{width:10px;height:10px;border-radius:50%;background:var(--bad);box-shadow:0 0 8px var(--bad)}
.dot.on{background:var(--good);box-shadow:0 0 8px var(--good)}
.iconbtn{border:1px solid var(--line);background:var(--card);color:var(--text);border-radius:12px;height:36px;min-width:44px;font-size:15px;padding:0 10px}
.view{display:none}.view.show{display:block}
.hero{position:relative;border-radius:22px;overflow:hidden;background:radial-gradient(120% 90% at 50% 0%,#23286b 0%,#0d0f2e 70%);border:1px solid var(--line);margin-top:6px}
html.red .hero{background:radial-gradient(120% 90% at 50% 0%,#2a0505 0%,#120000 70%)}
.hero svg{display:block;width:100%;height:150px}
#sky{transform-origin:160px 24px}
.hero.go #sky{animation:spin 300s linear infinite}
@keyframes spin{to{transform:rotate(-360deg)}}
.tw{animation:tw 3s ease-in-out infinite}
@keyframes tw{50%{opacity:.25}}
#shoot{opacity:0;animation:shoot 11s ease-in 3s infinite}
@keyframes shoot{0%{opacity:0;transform:translate(0,0)}2%{opacity:1}9%{opacity:0;transform:translate(-150px,60px)}100%{opacity:0}}
#moon{transition:opacity .6s}
.status{padding:12px 16px 16px}
.status h2{margin:0;font-size:24px;font-weight:700}
.status p{margin:2px 0 0;color:var(--muted);font-size:15px;min-height:21px}
.banner{display:none;margin:10px 0 0;padding:12px 14px;border-radius:14px;background:rgba(255,120,120,.12);border:1px solid rgba(255,120,120,.35);color:var(--bad);font-size:15px}
.banner.show{display:block}
.seg{display:flex;background:var(--card);border:1px solid var(--line);border-radius:14px;padding:4px;gap:4px;margin-top:12px}
.seg button{flex:1;border:0;background:none;color:var(--muted);font:inherit;font-weight:600;border-radius:10px;min-height:44px;font-size:16px}
.seg button.on{background:var(--btn);color:var(--text);box-shadow:0 1px 6px rgba(0,0,0,.35)}
.seg.small button{min-height:38px;font-size:14px}
.big{display:flex;align-items:center;justify-content:center;gap:10px;width:100%;margin-top:12px;min-height:64px;border:0;border-radius:20px;
font:inherit;font-size:21px;font-weight:700;color:#1b1640;background:linear-gradient(180deg,#ffe08a,#ffc94d);box-shadow:0 6px 20px rgba(255,201,77,.25)}
.big.pause{color:var(--text);background:var(--btn);box-shadow:none;border:1px solid var(--line)}
html.red .big{color:#1a0000;background:linear-gradient(180deg,#ff6b6b,#d94040)}
.big .sym{font-size:26px;line-height:1}
.card{background:var(--card);border:1px solid var(--line);border-radius:20px;padding:14px;margin-top:12px}
.card h3{margin:0 0 4px;font-size:17px}
.card p,.card li{color:var(--muted);font-size:15px;margin:4px 0}
.card ol{padding-left:20px;margin:6px 0}
.nudge{display:flex;gap:12px;margin-top:10px}
.nudge button{flex:1;min-height:84px;border-radius:18px;border:1px solid var(--line);background:var(--btn);color:var(--text);font-size:34px;font-weight:700;touch-action:none}
.nudge button.on{background:var(--accent);color:#0b0d26;transform:scale(.97)}
.tip{color:var(--muted);text-align:center;font-size:14px;margin:16px 8px 0;min-height:40px}
.row{display:flex;align-items:center;justify-content:space-between;gap:10px;padding:8px 0;border-top:1px solid var(--line)}
.row:first-of-type{border-top:0}
.row label{color:var(--text);font-size:15px}
.row small{display:block;color:var(--muted);font-size:13px}
input,select{font:inherit;font-size:17px;color:var(--text);background:rgba(0,0,0,.25);border:1px solid var(--line);border-radius:10px;padding:8px 10px;width:110px;text-align:right}
select{text-align:left}
.btns{display:flex;gap:8px;margin-top:10px;flex-wrap:wrap}
.btn{flex:1;min-height:46px;border-radius:14px;border:1px solid var(--line);background:var(--btn);color:var(--text);font:inherit;font-weight:600;font-size:16px;padding:0 10px}
.btn.primary{background:linear-gradient(180deg,#ffe08a,#ffc94d);color:#1b1640;border:0}
html.red .btn.primary{background:#d94040;color:#1a0000}
.btn:disabled{opacity:.4}
.num{font-size:30px;font-weight:700;color:var(--gold);font-variant-numeric:tabular-nums}
.kv{display:grid;grid-template-columns:auto auto;gap:4px 12px;font-size:14px;color:var(--muted);margin-top:6px}
.kv b{color:var(--text);font-weight:600;text-align:right;font-variant-numeric:tabular-nums}
details{margin-top:8px;color:var(--muted);font-size:14px}summary{color:var(--accent);min-height:32px}
.lock{text-align:center;padding:26px 16px}
.hold{position:relative;overflow:hidden}
.hold i{position:absolute;left:0;top:0;bottom:0;width:0;background:rgba(255,214,102,.35)}
.hold.ing i{width:100%;transition:width 1.2s linear}
.hold span{position:relative}
nav{position:fixed;left:0;right:0;bottom:0;display:flex;background:rgba(10,11,32,.92);-webkit-backdrop-filter:blur(12px);backdrop-filter:blur(12px);
border-top:1px solid var(--line);padding:6px 16px calc(env(safe-area-inset-bottom) + 6px)}
html.red nav{background:rgba(18,0,0,.95)}
nav button{flex:1;border:0;background:none;color:var(--muted);font:inherit;font-size:12px;font-weight:600;min-height:50px;display:flex;flex-direction:column;align-items:center;gap:2px}
nav button b{font-size:22px;line-height:1}
nav button.on{color:var(--gold)}
#toast{position:fixed;left:16px;right:16px;bottom:calc(env(safe-area-inset-bottom) + 76px);text-align:center;pointer-events:none;opacity:0;transition:opacity .25s}
#toast span{display:inline-block;background:rgba(0,0,0,.78);color:#fff;padding:10px 16px;border-radius:14px;font-size:15px}
html.red #toast span{color:#ff6b6b}
#toast.show{opacity:1}
footer{text-align:center;color:var(--muted);font-size:13px;margin-top:18px}
footer b{color:var(--pink)}
</style></head><body>
<header>
  <h1>Gemma's Telescope <small>&#9829;</small></h1>
  <span class="dot" id="dot" title="connection"></span>
  <button class="iconbtn" id="redbtn" aria-label="Red night light">&#9789; Red</button>
</header>

<section class="view show" id="v-home">
  <div class="hero" id="hero">
    <svg viewBox="0 0 320 150" aria-hidden="true">
      <g id="sky"></g>
      <g id="shoot"><line x1="290" y1="18" x2="318" y2="8" stroke="#dfe4ff" stroke-width="1.5" stroke-linecap="round" opacity=".7"/><circle cx="290" cy="18" r="2" fill="#fff"/></g>
      <g id="moon" opacity="0"><mask id="mm"><rect width="320" height="150" fill="#fff"/><circle cx="262" cy="40" r="22" fill="#000"/></mask>
        <circle cx="250" cy="50" r="24" fill="#f5e8be" mask="url(#mm)"/></g>
      <polygon id="bigstar" fill="#ffd666" points="160,58 166,74 183,74 169,84 174,100 160,90 146,100 151,84 137,74 154,74"/>
    </svg>
    <div class="status"><h2 id="title">Connecting&hellip;</h2><p id="sub">Looking for the telescope</p></div>
  </div>
  <div class="banner" id="banner"></div>

  <div class="seg" id="target">
    <button data-m="stars">&#9733; Stars</button><button data-m="moon">&#9790; Moon</button>
  </div>
  <button class="big" id="go"><span class="sym">&#9851;&#xFE0E;</span><span id="golabel">Start following</span></button>

  <div class="card">
    <h3>Nudge the view</h3>
    <p>Press and hold an arrow to move the telescope. Let go to stop.</p>
    <div class="nudge"><button id="nl" aria-label="Nudge left">&laquo;</button><button id="nr" aria-label="Nudge right">&raquo;</button></div>
    <div class="seg small" id="speed">
      <button data-s="0">gentle</button><button data-s="1">slow</button><button data-s="2">fast</button><button data-s="3">zoom</button>
    </div>
    <p id="speedhint" style="margin-top:8px"></p>
  </div>
  <p class="tip" id="tip"></p>
  <footer>Made with love by Ben <b>&#9829;</b></footer>
</section>

<section class="view" id="v-set">
  <div class="card lock" id="lock">
    <h3>Settings</h3>
    <p>For setting up the mount and fine-tuning the speed. Changes are saved on the telescope.</p>
    <button class="btn primary hold" id="unlock" style="width:100%;margin-top:12px"><i></i><span>Hold to unlock</span></button>
  </div>
  <div id="settings" style="display:none">
    <div class="card">
      <h3>Calibrate to the stars</h3>
      <div id="cal-idle">
        <ol>
          <li>Pick a bright star roughly due south, about halfway up the sky.</li>
          <li>Use your strongest eyepiece, put the star in the middle, and start following the <b>Stars</b>.</li>
          <li>Tap <b>Start</b>. Whenever the star drifts, nudge it back to the middle on <b>gentle</b>.</li>
          <li>After 30 minutes or more, centre it carefully and tap <b>Finish</b>.</li>
        </ol>
        <p id="cal-note" style="color:var(--bad)"></p>
        <div class="btns"><button class="btn primary" id="cal-start">Start calibration</button></div>
      </div>
      <div id="cal-run" style="display:none">
        <p>Keep the star in the middle. Longer is more accurate.</p>
        <div class="num" id="cal-time">0:00</div>
        <div class="kv"><span>Nudged so far</span><b id="cal-nudge">0&Prime;</b><span>Accuracy now</span><b id="cal-acc">&ndash;</b></div>
        <div class="btns"><button class="btn" id="cal-cancel">Cancel</button><button class="btn primary" id="cal-finish">Finish</button></div>
      </div>
      <div id="cal-res" style="display:none">
        <p>The mount needs this speed correction:</p>
        <div class="num" id="cal-ppm">0 ppm</div>
        <p id="cal-meaning"></p>
        <details><summary>Show the working</summary><div class="kv" id="cal-work"></div>
          <p>Rate needed = steps made &divide; time (the star was centred at both ends, so nudges count). Correction = (rate needed &divide; nominal sidereal rate &minus; 1) &times; 10<sup>6</sup>. The accuracy figure assumes you centred the star to within 10&Prime; each time.</p></details>
        <p id="cal-warn" style="color:var(--bad)"></p>
        <div class="btns"><button class="btn" id="cal-discard">Discard</button><button class="btn primary" id="cal-apply">Use this</button></div>
      </div>
    </div>

    <div class="card">
      <h3>Fine-tune speed</h3>
      <p>Positive makes it follow a little faster. 1 ppm is about 1.3&Prime; per day.</p>
      <div class="row"><label>Trim now</label><span class="num" id="trim" style="font-size:22px">0</span></div>
      <div class="btns"><button class="btn" data-t="-10">&minus;10</button><button class="btn" data-t="-1">&minus;1</button><button class="btn" data-t="1">+1</button><button class="btn" data-t="10">+10</button></div>
      <div class="row"><label>Set exactly (ppm)</label><input id="trim-in" type="number" inputmode="decimal" step="0.1"></div>
      <div class="btns"><button class="btn" id="trim-zero">Reset to 0</button><button class="btn primary" id="trim-set">Set</button></div>
    </div>

    <div class="card">
      <h3>Direction</h3>
      <p>If a star runs away faster with tracking on than off, flip this.</p>
      <div class="seg" id="dir"><button data-d="normal">Normal</button><button data-d="reversed">Reversed</button></div>
    </div>

    <div class="card">
      <h3>Gearing</h3>
      <p>Only change these if the mount or motor changes.</p>
      <div class="row"><label>Worm wheel teeth<small>EQ2: 100 (not yet checked)</small></label><input id="g-teeth" type="number" inputmode="numeric"></div>
      <div class="row"><label>Worm starts<small>usually 1</small></label><input id="g-starts" type="number" inputmode="numeric"></div>
      <div class="row"><label>Belt ratio<small>1 = direct, 3 = 20T&rarr;60T belt</small></label><input id="g-belt" type="number" inputmode="decimal" step="0.01"></div>
      <div class="row"><label>Motor steps per turn</label><select id="g-motor"><option>200</option><option>400</option></select></div>
      <div class="kv" id="g-preview"></div>
      <div class="btns"><button class="btn" id="g-defaults">Restore defaults</button><button class="btn primary" id="g-save">Save gearing</button></div>
    </div>

    <div class="card">
      <h3>About</h3>
      <div class="kv" id="about"></div>
      <p style="margin-top:8px">The motor current is fixed in the firmware for safety and can't be changed here.</p>
      <div class="btns"><button class="btn" id="relock">Lock settings</button></div>
    </div>
  </div>
</section>

<nav><button class="on" data-v="home"><b>&#9733;</b>Telescope</button><button data-v="set"><b>&#9881;&#xFE0E;</b>Settings</button></nav>
<div id="toast"><span></span></div>

<script>
const $=s=>document.querySelector(s),$$=s=>document.querySelectorAll(s);
const SPEEDS=[['gentle','for centring things'],['slow','for small moves'],['fast','for bigger moves'],['zoom','for finding things']];
const TIPS=['Point the mount\u2019s axis at Polaris before you start.','Use gentle to centre things and zoom to find them.',
 'Moon mode follows the Moon, which drifts slowly against the stars.','Red light (top right) keeps your eyes used to the dark.',
 'Add this to your Home Screen: tap Share, then Add to Home Screen.','The tracker\u2019s >> button shows the Wi-Fi details for your phone.'];
let st=null,ok=false,unlocked=sessionStorage.getItem('u')==='1',busy=0,tipI=0;

// sky
(function(){const g=$('#sky');let h='';const r=(a,b)=>a+Math.random()*(b-a);
 for(let i=0;i<46;i++){const x=r(-60,380),y=r(-60,170),s=r(.5,1.6);h+=`<circle class="${i%3?'':'tw'}" style="animation-delay:${r(0,3).toFixed(2)}s" cx="${x.toFixed(1)}" cy="${y.toFixed(1)}" r="${s.toFixed(2)}" fill="#dfe2ff" opacity="${r(.4,1).toFixed(2)}"/>`}
 h+='<circle cx="160" cy="24" r="2.2" fill="#fff"/>';g.innerHTML=h})();

function toast(m){const t=$('#toast');t.firstChild.textContent=m;t.classList.add('show');clearTimeout(toast.t);toast.t=setTimeout(()=>t.classList.remove('show'),2200)}
async function cmd(c,quiet){busy++;try{const r=await fetch('/api/cmd',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'c='+encodeURIComponent(c)});
 const j=await r.json();if(!quiet||!j.ok)toast(j.msg);if(!c.startsWith('nudge'))poll();return j.ok}catch(e){toast('Can\u2019t reach the telescope');return false}finally{busy--}}
function fmt(s){s=Math.floor(s);const h=Math.floor(s/3600),m=Math.floor(s/60)%60,ss=s%60;return h?`${h}h ${String(m).padStart(2,'0')}m`:`${m}m ${String(ss).padStart(2,'0')}s`}
function mmss(s){s=Math.floor(s);return Math.floor(s/60)+':'+String(s%60).padStart(2,'0')}

async function poll(){const ac=new AbortController(),to=setTimeout(()=>ac.abort(),3000);
 try{const r=await fetch('/api/status',{cache:'no-store',signal:ac.signal});st=await r.json();ok=true;render()}
 catch(e){ok=false;render()}finally{clearTimeout(to)}}

function render(){
 $('#dot').classList.toggle('on',ok);
 const b=$('#banner');
 if(!ok){$('#title').textContent='Can\u2019t reach it';$('#sub').textContent='Is the telescope on, and your phone on the same Wi-Fi?';b.classList.remove('show');return}
 const s=st,moon=s.moon,nud=Math.abs(s.nudge)>0.01;
 $('#hero').classList.toggle('go',s.tracking);$('#moon').setAttribute('opacity',moon?1:0);$('#bigstar').setAttribute('opacity',moon?.25:1);
 let t,sub;
 if(nud){t=s.nudge<0?'\u00ab Nudging':'Nudging \u00bb';sub=SPEEDS[s.speed][0]+' speed'}
 else if(s.tracking){t=moon?'Following the Moon':'Following the stars';sub=(s.cal.active?'Calibrating \u00b7 ':'')+'for '+fmt(s.tracked_s)}
 else{t='Paused';sub='Ready when you are!'}
 $('#title').textContent=t;$('#sub').textContent=sub;
 b.textContent=s.fault?'Oops! The motor stopped. Ask Ben for help.':'';b.classList.toggle('show',s.fault);
 $$('#target button').forEach(x=>x.classList.toggle('on',(x.dataset.m==='moon')===moon));
 $('#golabel').textContent=s.tracking?'Pause':(moon?'Start following the Moon':'Start following the stars');
 $('#go').classList.toggle('pause',s.tracking);
 $$('#speed button').forEach(x=>x.classList.toggle('on',+x.dataset.s===s.speed));
 $('#speedhint').textContent=SPEEDS[s.speed][0]+': '+SPEEDS[s.speed][1];
 renderSettings()}

function renderSettings(){if(!st)return;const s=st,c=s.cal;
 $('#trim').textContent=(s.cfg.trim>0?'+':'')+s.cfg.trim.toFixed(1)+' ppm';
 $$('#dir button').forEach(x=>x.classList.toggle('on',(x.dataset.d==='normal')===(s.dir>0)));
 for(const k of ['teeth','starts','belt','motor']){const el=$('#g-'+k);if(document.activeElement!==el&&!el.dataset.dirty)el.value=s.cfg[k]}
 preview();
 $('#cal-idle').style.display=!c.active&&!c.has_result?'':'none';$('#cal-run').style.display=c.active?'':'none';$('#cal-res').style.display=!c.active&&c.has_result?'':'none';
 $('#cal-note').textContent=c.note?'Last calibration stopped: '+c.note+'.':(s.moon?'Switch to Stars first.':(!s.tracking?'Start following the stars first.':''));
 $('#cal-start').disabled=s.moon||!s.tracking;
 if(c.active){$('#cal-time').textContent=mmss(c.elapsed_s);$('#cal-nudge').textContent=(c.nudge_arcsec>0?'+':'')+c.nudge_arcsec.toFixed(0)+'\u2033';
  $('#cal-acc').textContent=c.elapsed_s>5?'\u00b1'+(10/(15.041*c.elapsed_s)*1e6).toFixed(0)+' ppm':'\u2013';$('#cal-finish').disabled=c.elapsed_s<120}
 if(c.has_result){const p=c.ppm;$('#cal-ppm').textContent=(p>0?'+':'')+p.toFixed(1)+' ppm';
  $('#cal-meaning').textContent=Math.abs(p)<1?'Spot on: no change needed.':`It was following ${p>0?'too slowly':'too fast'} by ${(Math.abs(p)*86400*15.041/1e6).toFixed(0)}\u2033 a day.`;
  $('#cal-work').innerHTML=`<span>Time</span><b>${mmss(c.elapsed_s)}</b><span>Measured correction</span><b>${p.toFixed(2)} ppm</b><span>Accuracy (10\u2033 centring)</span><b>\u00b1${c.pm10.toFixed(0)} ppm</b><span>Trim now</span><b>${s.cfg.trim.toFixed(2)} ppm</b>`;
  let w='';if(Math.abs(p)>s.cfg.trim_limit){const f=1+p/1e6,tt=s.cfg.teeth*f,rt=Math.round(tt);
   w=`That\u2019s ${(p/1e4).toFixed(2)}% out, too much for a trim: the gearing setting is probably wrong.`+(Math.abs(tt-rt)<0.03&&rt!==s.cfg.teeth?` A ${rt}-tooth worm wheel would fit.`:'')}
  $('#cal-warn').textContent=w;$('#cal-apply').disabled=!!w}
 $('#about').innerHTML=`<span>Network</span><b>${s.net.hotspot?'Hotspot':'Home Wi-Fi'}</b><span>Address</span><b>${s.net.ip}</b>`+
  `<span>Motor current</span><b>${s.cfg.current_ma} mA</b><span>Microsteps</span><b>${s.cfg.microsteps}</b>`+
  `<span>Steps per RA turn</span><b>${s.rate.steps_per_rev.toLocaleString('en-GB')}</b><span>Star speed</span><b>${s.rate.sidereal_hz.toFixed(4)} steps/s</b>`+
  `<span>Moon speed</span><b>\u00d7${s.rate.lunar_factor.toFixed(6)}</b><span>Per microstep</span><b>${s.rate.arcsec_per_step.toFixed(3)}\u2033</b>`+
  `<span>Fastest nudge</span><b>\u00d7${s.rate.max_x.toFixed(0)}</b><span>Firmware</span><b>${s.build}</b>`}

function preview(){const v=k=>parseFloat($('#g-'+k).value)||0,steps=v('motor')*(st?st.cfg.microsteps:256)*v('teeth')/(v('starts')||1)*v('belt');
 $('#g-preview').innerHTML=steps>0?`<span>Steps per RA turn</span><b>${Math.round(steps).toLocaleString('en-GB')}</b><span>Star speed</span><b>${(steps/86164.09).toFixed(4)} steps/s</b><span>Per microstep</span><b>${(1296000/steps).toFixed(3)}\u2033</b>`:''}

// controls
$('#go').onclick=()=>cmd('toggle');
$$('#target button').forEach(b=>b.onclick=()=>cmd('mode '+b.dataset.m));
$$('#speed button').forEach(b=>b.onclick=()=>cmd('speed '+b.dataset.s,true));
function hold(btn,d){let t=null;const send=()=>cmd('nudge '+d,true);
 const stop=()=>{if(!t)return;clearInterval(t);t=null;btn.classList.remove('on');cmd('nudge 0',true)};
 btn.addEventListener('pointerdown',e=>{e.preventDefault();try{btn.setPointerCapture(e.pointerId)}catch(_){}if(t)return;btn.classList.add('on');send();t=setInterval(send,250)});
 ['pointerup','pointercancel','lostpointercapture'].forEach(ev=>btn.addEventListener(ev,stop));
 btn.addEventListener('contextmenu',e=>e.preventDefault());window.addEventListener('blur',stop);document.addEventListener('visibilitychange',stop)}
hold($('#nl'),-1);hold($('#nr'),1);
$('#redbtn').onclick=()=>{const r=document.documentElement.classList.toggle('red');localStorage.setItem('red',r?'1':'0')};
if(localStorage.getItem('red')==='1')document.documentElement.classList.add('red');
$$('nav button').forEach(b=>b.onclick=()=>{$$('nav button').forEach(x=>x.classList.toggle('on',x===b));$$('.view').forEach(v=>v.classList.remove('show'));$('#v-'+b.dataset.v).classList.add('show');scrollTo(0,0)});

// settings
function showLock(){$('#lock').style.display=unlocked?'none':'';$('#settings').style.display=unlocked?'':'none'}
(function(){const u=$('#unlock');let t=null;const end=()=>{clearTimeout(t);u.classList.remove('ing')};
 u.addEventListener('pointerdown',e=>{e.preventDefault();u.classList.add('ing');t=setTimeout(()=>{unlocked=true;sessionStorage.setItem('u','1');end();showLock();renderSettings()},1200)});
 ['pointerup','pointercancel','pointerleave'].forEach(ev=>u.addEventListener(ev,end));u.addEventListener('contextmenu',e=>e.preventDefault())})();
$('#relock').onclick=()=>{unlocked=false;sessionStorage.removeItem('u');showLock()};
$('#cal-start').onclick=()=>cmd('cal start');$('#cal-finish').onclick=()=>cmd('cal finish');
$('#cal-cancel').onclick=()=>{if(confirm('Stop calibrating?'))cmd('cal cancel')};
$('#cal-apply').onclick=()=>cmd('cal apply');$('#cal-discard').onclick=()=>cmd('cal cancel');
$$('[data-t]').forEach(b=>b.onclick=()=>st&&cmd('trim '+(st.cfg.trim+ +b.dataset.t).toFixed(2)));
$('#trim-set').onclick=()=>{const v=$('#trim-in').value;if(v!=='')cmd('trim '+v)};$('#trim-zero').onclick=()=>cmd('trim 0');
$$('#dir button').forEach(b=>b.onclick=()=>cmd('dir '+b.dataset.d));
['teeth','starts','belt','motor'].forEach(k=>{const el=$('#g-'+k);el.addEventListener('input',()=>{el.dataset.dirty=1;preview()});el.addEventListener('change',()=>{el.dataset.dirty=1;preview()})});
$('#g-save').onclick=async()=>{if(!st)return;let changed=0,good=true;
 for(const k of ['teeth','starts','belt','motor']){const el=$('#g-'+k),v=parseFloat(el.value);
  if(v!==st.cfg[k]){changed++;good=await cmd('set '+k+' '+el.value)&&good}delete el.dataset.dirty}
 if(!changed)toast('Nothing changed');poll()};
$('#g-defaults').onclick=()=>{if(confirm('Restore the default gearing (100 teeth, 1 start, direct drive, 200 steps) and set the trim to 0?')){
 ['teeth','starts','belt','motor'].forEach(k=>delete $('#g-'+k).dataset.dirty);cmd('defaults')}};

function nextTip(){$('#tip').textContent='Tip: '+TIPS[tipI++%TIPS.length]}
showLock();nextTip();setInterval(nextTip,9000);poll();
setInterval(()=>{if(!document.hidden&&!busy)poll()},1000);
</script>
</body></html>)HTMLPAGE";
