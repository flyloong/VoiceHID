export const directions=['ArrowUp','ArrowDown','ArrowLeft','ArrowRight'];
export const defenseKeys=['ShiftLeft','Space'];
export const allKeys=[...directions,...defenseKeys];
export const names={ArrowUp:'上',ArrowDown:'下',ArrowLeft:'左',ArrowRight:'右',ShiftLeft:'闪',Space:'防'};
export function keysFor(set){
 return set==='all'?allKeys:set==='defense'?defenseKeys:directions;
}
export function captureKey(event,keySet){
 const allowed=keysFor(keySet);
 const code=defenseKeys.includes(event.code)?event.code:event.key;
 return allowed.includes(code)?code:null;
}
export function db(value){return 20*Math.log10(Math.max(value,1e-7));}
export function detectSpeech(bins,threshold=-35){
 const result=[];let start=null,hot=0,quiet=0,lastHot=0;
 for(let i=0;i<bins.length;i++){
  const level=db(bins[i].rms);
  if(start===null){hot=level>=threshold?hot+1:0;if(hot>=2){start=bins[i-1].t;lastHot=bins[i].t+.01;quiet=0;}}
  else{
   if(level>=threshold-6){lastHot=bins[i].t+.01;quiet=0;}else quiet++;
   if(quiet>=8){if(lastHot-start>=.06)result.push({start,end:lastHot,expected:'',downId:null,manual:false});start=null;hot=0;}
  }
 }
 if(start!==null && lastHot-start>=.06)result.push({start,end:lastHot,expected:'',downId:null,manual:false});
 return result;
}
export function observeAudioClock(anchors, audioEndMs, receivedPerf){
 const point={second:Math.floor(audioEndMs/1000),audioEndMs,receivedPerf};
 const last=anchors.at(-1);
 // In each second, favor the block with the least added delivery delay.
 if(!last||last.second!==point.second)anchors.push(point);
 else if(receivedPerf-audioEndMs<last.receivedPerf-last.audioEndMs)anchors[anchors.length-1]=point;
 else return false;
 return true;
}
export function audioTimeAt(anchors, perf){
 let low=0,high=anchors.length;
 while(low<high){
  const mid=Math.floor((low+high)/2);
  if(anchors[mid].receivedPerf<=perf)low=mid+1;
  else high=mid;
 }
 const before=anchors[low-1],after=anchors[low];
 if(before&&after){
  const fraction=(perf-before.receivedPerf)/(after.receivedPerf-before.receivedPerf);
  return (before.audioEndMs+fraction*(after.audioEndMs-before.audioEndMs))/1000;
 }
 const edge=before??after;
 return (edge.audioEndMs+perf-edge.receivedPerf)/1000;
}
export function pairs(events){
 const result=[],held=new Map();
 for(const e of events){if(!Object.hasOwn(names,e.key))continue;const key=e.source+':'+e.key;
  if(e.type==='down'&&!held.has(key))held.set(key,e);
  if(e.type==='up'&&held.has(key)){result.push({down:held.get(key),up:e});held.delete(key);}
 }
 for(const down of held.values())result.push({down,up:null});
 return result.sort((a,b)=>a.down.t-b.down.t);
}
export function autoMatch(segments,events){
 const available=events.filter(e=>Object.hasOwn(names,e.key)&&e.type==='down'&&!e.synthetic&&['keyboard','demo'].includes(e.source));const used=new Set();
 for(let i=0;i<segments.length;i++){
  const s=segments[i],next=segments[i+1]?.start??Infinity;
  const options=available.filter(e=>!used.has(e.id)&&(!s.expected||e.key===s.expected)&&e.t>=s.start-.3&&e.t<Math.min(s.start+1.5,next));
  options.sort((a,b)=>Math.abs(a.t-s.start)-Math.abs(b.t-s.start));
  s.downId=options[0]?.id??null;if(options.length)used.add(options[0].id);
 }
 return segments;
}
export function measurements(segments,events,correctionMs=0){
 const keyed=pairs(events);const counts=new Map();for(const s of segments)if(s.downId!==null)counts.set(s.downId,(counts.get(s.downId)||0)+1);
 return segments.map((s,i)=>{
  const p=keyed.find(v=>v.down.id===s.downId),warnings=[];
  if(!p)warnings.push('未匹配按键');
  if(counts.get(s.downId)>1)warnings.push('同一按键被重复匹配');
  if(p&&!['keyboard','demo'].includes(p.down.source))warnings.push('屏幕按钮不计入统计');
  if(p?.down.synthetic)warnings.push('人工补齐事件');
  if(p&&s.expected&&p.down.key!==s.expected)warnings.push('按键不匹配');
  const validRange=Number.isFinite(s.start)&&Number.isFinite(s.end)&&s.start>=0&&s.end>s.start;
  if(!validRange)warnings.push('语音区间无效');
  const downMs=p&&validRange?(p.down.t-s.start)*1000:null;
  const upValid=p?.up&&!p.up.synthetic;
  return {index:i+1,start:s.start,end:s.end,expected:s.expected,key:p?.down.key??'',source:p?.down.source??'',
   downTime:p?.down.t??null,upTime:p?.up?.t??null,downMs,correctedMs:downMs===null?null:downMs+correctionMs,
   upMs:upValid&&validRange?(p.up.t-s.end)*1000:null,holdMs:upValid?(p.up.t-p.down.t)*1000:null,
   valid:!warnings.length,warnings,upSynthetic:!!p?.up?.synthetic};
 });
}
export function stats(values){
 const a=values.filter(Number.isFinite).sort((a,b)=>a-b);if(!a.length)return {n:0};
 const q=p=>{const t=(a.length-1)*p,i=Math.floor(t);return a[i]+(a[Math.ceil(t)]-a[i])*(t-i);};
 return {n:a.length,mean:a.reduce((s,v)=>s+v,0)/a.length,median:q(.5),p90:q(.9),min:a[0],max:a.at(-1)};
}
export function wav16(chunks,sampleRate){
 const n=chunks.reduce((s,v)=>s+v.length,0),buffer=new ArrayBuffer(44+n*2),v=new DataView(buffer);
 const str=(i,s)=>{for(let j=0;j<s.length;j++)v.setUint8(i+j,s.charCodeAt(j));};
 str(0,'RIFF');v.setUint32(4,36+n*2,true);str(8,'WAVE');str(12,'fmt ');v.setUint32(16,16,true);v.setUint16(20,1,true);v.setUint16(22,1,true);v.setUint32(24,sampleRate,true);v.setUint32(28,sampleRate*2,true);v.setUint16(32,2,true);v.setUint16(34,16,true);str(36,'data');v.setUint32(40,n*2,true);
 let offset=44;for(const chunk of chunks)for(const x of chunk){v.setInt16(offset,Math.round(Math.max(-1,Math.min(1,x))*(x<0?32768:32767)),true);offset+=2;}
 return buffer;
}
