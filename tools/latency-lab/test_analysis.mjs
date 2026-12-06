import assert from 'node:assert/strict';
import {allKeys,captureKey,detectSpeech,keysFor,pairs,autoMatch,measurements,stats,wav16,observeAudioClock,audioTimeAt} from './analysis.mjs';
const bins=Array.from({length:200},(_,i)=>({t:i/100,rms:i>=50&&i<80?.1:.0001,peak:.2}));
const segments=detectSpeech(bins,-35);assert.equal(segments.length,1);assert.equal(segments[0].start,.5);assert.equal(segments[0].end,.8);
const events=[{id:0,key:'ArrowUp',type:'down',t:.62,source:'keyboard'},{id:1,key:'ArrowUp',type:'down',t:.63,source:'keyboard'},{id:2,key:'ArrowUp',type:'up',t:.9,source:'keyboard'}];
assert.equal(pairs(events).length,1);autoMatch(segments,events);assert.equal(segments[0].downId,0);
let m=measurements(segments,events,15)[0];assert(Math.abs(m.downMs-120)<1e-8);assert(Math.abs(m.correctedMs-135)<1e-8);assert(Math.abs(m.upMs-100)<1e-8);assert(m.valid);
events[2].synthetic=true;assert.equal(measurements(segments,events)[0].upMs,null);
events[0].source='screen';assert(!measurements(segments,events)[0].valid);events[0].source='keyboard';
assert(!measurements([segments[0],segments[0]],events)[0].valid);
assert(!measurements([{...segments[0],expected:'ArrowRight'}],events)[0].valid);
events[0].t=.45;assert(measurements(segments,events)[0].downMs<0);
const s=stats([120,160,140,180]);assert.equal(s.median,150);assert.equal(s.p90,174);
const wav=new DataView(wav16([new Float32Array([-1,0,1])],48000));assert.equal(wav.getUint32(40,true),6);assert.equal(wav.getInt16(44,true),-32768);assert.equal(wav.getInt16(48,true),32767);
console.log('PASS speech boundaries, repeat suppression, event pairing, auto match, latency math, correction, synthetic-up exclusion, manual-button exclusion, duplicate match, wrong direction, negative latency, quantiles, PCM WAV');

assert.equal(captureKey({key:'Shift',code:'ShiftLeft'},'defense'),'ShiftLeft');
assert.equal(captureKey({key:'Shift',code:'ShiftRight'},'defense'),null);
assert.equal(captureKey({key:' ',code:'Space'},'defense'),'Space');
assert.equal(captureKey({key:'ArrowUp',code:'ArrowUp'},'defense'),null);
assert.equal(captureKey({key:'ArrowUp'},'directions'),'ArrowUp');
assert.deepEqual(keysFor('all'),['ArrowUp','ArrowDown','ArrowLeft','ArrowRight','ShiftLeft','Space']);
for(const code of allKeys)assert.equal(captureKey({code,key:code==='ShiftLeft'?'Shift':code==='Space'?' ':code},'all'),code);
assert.equal(captureKey({code:'ShiftRight',key:'Shift'},'all'),null);
assert.equal(captureKey({code:'KeyX',key:'x'},'all'),null);
const defenseEvents=[
 {id:1,key:'ShiftLeft',type:'down',t:.62,source:'keyboard'},
 {id:2,key:'ShiftLeft',type:'up',t:.9,source:'keyboard'},
 {id:3,key:'Space',type:'down',t:1.16,source:'keyboard'},
 {id:4,key:'Space',type:'up',t:1.4,source:'keyboard'}
];
const defenseSegments=[
 {start:.5,end:.8,expected:'ShiftLeft',downId:null},
 {start:1,end:1.3,expected:'Space',downId:null}
];
const defenseRows=measurements(autoMatch(defenseSegments,defenseEvents),defenseEvents);
assert.deepEqual(defenseRows.map(r=>[r.valid,Math.round(r.downMs),Math.round(r.upMs)]),[
 [true,120,100],[true,160,100]
]);
console.log('PASS Left Shift and Space capture, match, and delay analysis');

const anchors=[];
const perfAt=audioMs=>900+audioMs*1.001;
for(let second=0;second<45;second++){
 const t=second*1000;
 observeAudioClock(anchors,t+20,perfAt(t+20)+35);
 observeAudioClock(anchors,t+500,perfAt(t+500));
 assert.equal(observeAudioClock(anchors,t+800,perfAt(t+800)+100),false);
}
assert.equal(anchors.length,45);
assert.equal(anchors[0].audioEndMs,500);
assert.ok(Math.abs(audioTimeAt(anchors,perfAt(200))-.2)<.001);
for(const t of [750,30090,36400,42005]){
 assert.ok(Math.abs(audioTimeAt(anchors,perfAt(t))-t/1000)<1e-9);
}
assert.ok(Math.abs(audioTimeAt(anchors,perfAt(44750))-44.75)<.001);
console.log('PASS live audio clock alignment across startup offset, drift and delayed blocks');
