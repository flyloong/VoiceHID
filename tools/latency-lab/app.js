import {names,allKeys,keysFor,captureKey,db,detectSpeech,pairs,autoMatch,measurements,stats,wav16,observeAudioClock,audioTimeAt} from '/analysis.mjs';
const $=id=>document.getElementById(id);
const options=new URLSearchParams(location.search);
const portOption=options.get('port')?.toUpperCase();
if(/^COM[1-9][0-9]*$/.test(portOption??'')&&portOption!=='COM6'){
 $('profilePort').append(new Option(portOption,portOption));
 $('profilePort').value=portOption;
}
const requestedView=options.get('keys');
const initialView=requestedView==='defense'||requestedView==='all'?requestedView:'directions';
const visibleKeys=()=>keysFor($('keyView').value);
const analysisKeys=()=>keysFor(session?.keySet);
const spoken=()=>visibleKeys().map(key=>names[key]).join('、');
$('keyView').value=initialView;
$('profilePanel').hidden=initialView==='defense';
$('audioInfo').textContent='每次最长 5 分钟，结束后自动保存到本机。';
const captions={ArrowUp:'↑',ArrowDown:'↓',ArrowLeft:'←',ArrowRight:'→',ShiftLeft:'左 Shift',Space:'空格'};
for(const key of allKeys){
 const button=document.createElement('button'),caption=document.createElement('small');
 button.dataset.key=key;button.textContent=names[key];caption.textContent=captions[key];
 button.setAttribute('aria-label',names[key]+' · '+captions[key]);
 button.append(caption);$('pad').append(button);
}
let session=null,chunks=[],audioBlob=null,fullUrl=null,segmentUrl=null,stream=null,ctx=null,node=null;
let phase='idle',held=new Map(),nextId=0,firstFrame=null,expectedFrame=null,totalSamples=0;
let recognitionProfile=null,profileBusy=false;
function profileControls(){const busy=profileBusy||['starting','recording','stopping'].includes(phase);for(const id of ['profilePort','profilePorts','profileMode','profileApply','profileRead'])$(id).disabled=busy;}
async function profileCommand(apply){
 if(profileBusy||['starting','recording','stopping'].includes(phase))return;
 profileBusy=true;profileControls();$('start').disabled=true;$('profileStatus').textContent='正在等待板子确认…';
 try{
  const request={port:$('profilePort').value};if(apply)request.mode=Number($('profileMode').value);
  recognitionProfile=null;
  const result=await api('/api/profile',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(request)});
  recognitionProfile={...result,confirmedAt:new Date().toISOString()};$('profileMode').value=String(result.id);
  const parameters=Object.fromEntries(result.parameters.map(v=>v.split('=')));
  $('profileStatus').textContent='板子已确认：'+['快速','均衡','灵敏','防误触'][result.id]+' · 默认确认 '+parameters.confirm_ms+' ms · 换向 '+parameters.switch_ms+' ms · 松开 '+parameters.release_ms+' ms · 默认平均分门限 '+Math.round(Number(parameters.mean_q15)/32767*100)+'%';
 }catch(e){$('profileStatus').textContent=e.message;}finally{profileBusy=false;profileControls();controls();document.activeElement?.blur();document.body.tabIndex=0;document.body.focus();}
}
$('profileApply').onclick=()=>profileCommand(true);$('profileRead').onclick=()=>profileCommand(false);
$('profilePorts').onclick=async()=>{try{const rows=await api('/api/ports'),old=$('profilePort').value;$('profilePort').replaceChildren();for(const row of rows){const o=document.createElement('option');o.value=row.port;o.textContent=row.port+' · '+row.description;$('profilePort').append(o);}if(rows.some(p=>p.port===old))$('profilePort').value=old;else if(rows.some(p=>p.port==='COM6'))$('profilePort').value='COM6';}catch(e){$('profileStatus').textContent=e.message;}};
$('profilePort').onchange=()=>{recognitionProfile=null;$('profileStatus').textContent='端口已更改，请读取当前模式。';};
let binCount=0,binSum=0,binPeak=0,binStart=0,endResolve=null,drawDrag=null;
function audioTime(stamp){return audioTimeAt(session.clock.anchors,stamp);}
function refreshEventTimes(){
 for(const item of session.events)item.t=audioTime(item.perfStamp);
 for(const item of session.markers)item.t=audioTime(item.perfStamp);
}
function addMarker(type){
 const perfStamp=performance.now();
 session.markers.push({t:audioTime(perfStamp),perfStamp,type});
 requestDraw();
}
let drawPending=false;
function requestDraw(){
 if(drawPending)return;
 drawPending=true;
 requestAnimationFrame(()=>{drawPending=false;draw();});
}
const colors={ArrowUp:'#16858a',ArrowDown:'#357ab0',ArrowLeft:'#9b66b0',ArrowRight:'#bd8037',ShiftLeft:'#7351a0',Space:'#127e83'};
function notice(text,error=false){$('notice').textContent=text;$('notice').classList.toggle('error',error);}
function controls(){
 profileControls();
 const live=['starting','recording','stopping'].includes(phase),ready=!!session&&!live;
 $('start').disabled=live||profileBusy;$('stop').disabled=phase!=='recording';$('demo').disabled=live;$('device').disabled=live;
 for(const id of ['detect','add','match','save','json','csv','wav','full'])$(id).disabled=!ready;
 $('playback').controls=!live;
 $('threshold').disabled=live;$('correction').disabled=live;$('load').disabled=live;
 $('phase').textContent={idle:'待开始',starting:'等待麦克风',recording:'正在录制',stopping:'正在保存',stopped:session?.demo?'演示记录':'录制已结束'}[phase];
 $('phase').classList.toggle('recording',phase==='recording');
 requestDraw();
}
async function api(path,options={}){const r=await fetch(path,options);const d=await r.json();if(!r.ok)throw Error(d.error||'请求失败');return d;}
function setAudio(blob){
 if(fullUrl)URL.revokeObjectURL(fullUrl);if(segmentUrl)URL.revokeObjectURL(segmentUrl);
 audioBlob=blob;fullUrl=URL.createObjectURL(blob);segmentUrl=null;$('playback').src=fullUrl;
}
function metadata(){return {...session,threshold:Number($('threshold').value),correctionMs:Number($('correction').value)};}
const rfEnabled=options.get('rf')==='1';
let rfCaptureId=null;
async function rfRequest(action,id){
 return api('/api/rf/'+action,{method:'POST',headers:{'Content-Type':'application/json','X-VoiceHID-Test':'1'},body:JSON.stringify({id,port:$('profilePort').value})});
}
async function stopRF(){
 if(rfCaptureId===null)return;
 const id=rfCaptureId;
 rfCaptureId=null;
 try{
  session.rf=await rfRequest('stop',id);
  if(session.rf.error)session.warnings.push('调试串口：'+session.rf.error);
  if(!session.rf.rows.length)session.warnings.push('调试串口没有有效数据');
 }catch(e){session.warnings.push('调试串口：'+e.message);}
}
async function saveSession(){
 if(!session||!audioBlob)return;
 $('saveState').textContent='正在保存…';
 try{
  if(!session.id){const d=await api('/api/session',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(metadata())});session.id=d.id;
   await api('/api/audio?id='+d.id,{method:'PUT',headers:{'Content-Type':'audio/wav'},body:audioBlob});session.audioSaved=true;
  }else if(!session.audioSaved){await api('/api/audio?id='+session.id,{method:'PUT',headers:{'Content-Type':'audio/wav'},body:audioBlob});session.audioSaved=true;}
  const {segments,threshold,correctionMs}=metadata();
  await api('/api/annotations?id='+session.id,{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify({segments,threshold,correctionMs})});
  $('saveState').textContent='已保存到本机 · '+session.id.slice(0,8);await history();
 }catch(e){$('saveState').textContent='保存失败；请导出JSON和WAV保留数据';throw e;}
}
async function devices(){
 if(!navigator.mediaDevices?.enumerateDevices)return;
 const selected=$('device').value,list=await navigator.mediaDevices.enumerateDevices();$('device').replaceChildren(new Option('系统默认麦克风',''));
 list.filter(d=>d.kind==='audioinput'&&d.deviceId!=='default').forEach((d,i)=>$('device').add(new Option(d.label||'麦克风 '+(i+1),d.deviceId)));
 $('device').value=selected;
}
async function start(){
 if(profileBusy||['starting','recording','stopping'].includes(phase))return;
 try{
  if(session&&!session.demo&&!session.audioSaved)await saveSession();
  phase='starting';controls();notice('如有提示请允许麦克风。看到「正在录制」后说'+spoken()+'，保持页面在前台。');
  $('playback').pause();
  if(!navigator.mediaDevices?.getUserMedia)throw Error('当前浏览器不支持麦克风接口，请用Chrome或Edge打开 http://127.0.0.1:8771/');
  const device=$('device').value;
  stream=await navigator.mediaDevices.getUserMedia({audio:{deviceId:device?{exact:device}:undefined,channelCount:1,echoCancellation:false,noiseSuppression:false,autoGainControl:false},video:false});
  ctx=new AudioContext({sampleRate:48000,latencyHint:'interactive'});await ctx.audioWorklet.addModule('/processor.js');await ctx.resume();
  const source=ctx.createMediaStreamSource(stream);node=new AudioWorkletNode(ctx,'latency-capture',{numberOfInputs:1,numberOfOutputs:1,outputChannelCount:[1]});source.connect(node);node.connect(ctx.destination);
  session={version:1,demo:false,keySet:'all',recognitionProfile,sampleRate:ctx.sampleRate,duration:0,bins:[],events:[],segments:[],markers:[],warnings:[],
   started:new Date().toISOString(),timeOrigin:performance.timeOrigin,
   clock:{method:'PCM frame end to browser receipt; minimum delivery offset per second; microphone input latency is uncalibrated',anchors:[]},
   microphone:stream.getAudioTracks()[0].getSettings(),microphoneLabel:stream.getAudioTracks()[0].label,threshold:Number($('threshold').value),correctionMs:0};
  chunks=[];held.clear();nextId=0;firstFrame=null;expectedFrame=null;totalSamples=0;binCount=0;binSum=0;binPeak=0;$('correction').value=0;
  updatePad();
  $('saveState').textContent='录制中，结束后自动保存';
  if(rfEnabled){
   try{rfCaptureId=(await rfRequest('start')).id;}
   catch(e){session.warnings.push('调试串口：'+e.message);}
  }
  node.port.onmessage=e=>{
   const receivedPerf=performance.now();
   const d=e.data;
   if(d.kind==='ended'){endResolve?.();endResolve=null;return;}
   if(d.kind!=='pcm'||!session)return;
   const firstBlock=firstFrame===null;
   if(firstBlock){firstFrame=d.frame;expectedFrame=d.frame;}
   if(d.frame!==expectedFrame){session.warnings.push('音频帧不连续：'+expectedFrame+'→'+d.frame);notice('音频帧不连续，正在结束并保存；该记录需核对。',true);stop();return;}
   expectedFrame=d.frame+d.pcm.length;chunks.push(d.pcm);
   if((firstBlock||phase==='recording')&&observeAudioClock(session.clock.anchors,(expectedFrame-firstFrame)*1000/session.sampleRate,receivedPerf)){
    refreshEventTimes();
   }
   if(firstBlock){
    phase='recording';controls();
    document.body.tabIndex=-1;document.body.focus({preventScroll:true});
    notice(rfEnabled?'正在录制。请短促发声，每次间隔约一秒。'+(rfCaptureId?'调试串口同步记录中。':'调试串口未连接。'):
     '正在录制。请说'+spoken()+'，相邻口令留一点间隔，最后一次松键后再结束。');
   }
   const binSize=Math.round(ctx.sampleRate*.01);
   for(const x of d.pcm){if(!binCount)binStart=totalSamples/ctx.sampleRate;binSum+=x*x;binPeak=Math.max(binPeak,Math.abs(x));binCount++;totalSamples++;
    if(binCount===binSize){session.bins.push({t:binStart,rms:Math.sqrt(binSum/binCount),peak:binPeak});binCount=0;binSum=0;binPeak=0;}
   }
   session.duration=totalSamples/ctx.sampleRate;
   requestDraw();
   const bin=session.bins.at(-1);if(bin){const level=db(bin.rms);$('level').textContent=level.toFixed(1)+' dBFS';$('meter').style.width=Math.max(0,Math.min(100,(level+70)/70*100))+'%';}
   if(session.duration>=300&&phase==='recording')stop();
  };
  stream.getAudioTracks()[0].onended=()=>{if(phase==='recording'){session.warnings.push('麦克风设备中断');stop();}};
  node.port.postMessage('begin');await devices();
  $('audioInfo').textContent=`${session.microphoneLabel} · ${ctx.sampleRate} Hz · 单声道 · 降噪 ${session.microphone.noiseSuppression?'开':'关/未报告'} · 自动增益 ${session.microphone.autoGainControl?'开':'关/未报告'}`;
 }catch(e){await stopRF();stream?.getTracks().forEach(t=>t.stop());if(ctx)await ctx.close().catch(()=>{});stream=ctx=node=null;phase=session?'stopped':'idle';controls();notice('未能开始：'+e.message,true);}
}
function releaseHeld(reason){for(const [id,v] of [...held])recordKey(v.key,'up',v.source,performance.now(),true,reason);}
async function stop(){
 if(phase!=='recording')return;phase='stopping';releaseHeld('结束录制补齐');controls();
 try{
  let timer;const flushed=new Promise(resolve=>{endResolve=resolve;timer=setTimeout(()=>{if(endResolve===resolve){session.warnings.push('音频结束确认超时');endResolve=null;resolve();}},1500);});node.port.postMessage('end');await flushed;clearTimeout(timer);
  stream?.getTracks().forEach(t=>t.stop());node.disconnect();await ctx.close();stream=ctx=node=null;
  await stopRF();
  if(binCount){session.bins.push({t:binStart,rms:Math.sqrt(binSum/binCount),peak:binPeak});binCount=0;}
  session.audioDuration=totalSamples/session.sampleRate;session.duration=Math.max(session.audioDuration,(session.events.at(-1)?.t??0)+.01);
  setAudio(new Blob([wav16(chunks,session.sampleRate)],{type:'audio/wav'}));
  session.segments=autoMatch(detectSpeech(session.bins,Number($('threshold').value)),session.events);renderAnalysis();$('scroll').value=0;
  await saveSession();phase='stopped';controls();
  notice('已结束并保存。请试听核对每个语音区间和匹配的按键，再查看延迟统计。'+(session.warnings.length?' 记录有提示：'+session.warnings.join('；'):''));
 }catch(e){await stopRF();phase='stopped';controls();notice(e.message,true);}
}
function recordKey(key,type,source,stamp=performance.now(),synthetic=false,reason=''){
 const id=source+':'+key;
 if(type==='down'){if(held.has(id))return;held.set(id,{key,source});}else{if(!held.has(id))return;held.delete(id);}
 updatePad();if(!session||!['recording','stopping'].includes(phase)||firstFrame===null)return;
 const t=audioTime(stamp);
 session.events.push({id:nextId++,key,type,source,t,perfStamp:stamp,handlerPerf:performance.now(),synthetic,reason});
 requestDraw();
}
function updatePad(){for(const button of document.querySelectorAll('[data-key]'))button.classList.toggle('held',[...held.values()].some(v=>v.key===button.dataset.key));}
function keyboardEvent(event){
 const key=captureKey(event,'all');
 if(!key||phase!=='recording')return;
 event.preventDefault();
 if(!event.isTrusted||event.repeat)return;
 const stamp=event.timeStamp>1e12?event.timeStamp-performance.timeOrigin:event.timeStamp;
 recordKey(key,event.type==='keydown'?'down':'up','keyboard',stamp);
}
window.addEventListener('keydown',keyboardEvent,true);
window.addEventListener('keyup',keyboardEvent,true);
window.addEventListener('blur',()=>{if(phase==='recording'){releaseHeld('页面失焦补齐');addMarker('blur');notice('页面失去焦点：这段时间的键盘事件可能丢失，请返回页面。补齐的松键不计入延迟。',true);}});
document.addEventListener('visibilitychange',()=>{if(phase==='recording'&&document.hidden){releaseHeld('页面隐藏补齐');addMarker('hidden');}});
for(const b of document.querySelectorAll('[data-key]')){
 b.onpointerdown=e=>{if(phase!=='recording')return;e.preventDefault();b.setPointerCapture(e.pointerId);recordKey(b.dataset.key,'down','screen');};
 b.onpointerup=()=>recordKey(b.dataset.key,'up','screen');b.onpointercancel=()=>recordKey(b.dataset.key,'up','screen',performance.now(),true,'指针取消补齐');
}
function updateKeyView(){
 const keys=visibleKeys();
 for(const button of $('pad').querySelectorAll('[data-key]')){
  const key=button.dataset.key;
  button.hidden=!keys.includes(key);
  if(button.hidden&&held.has('screen:'+key)){
   recordKey(key,'up','screen',performance.now(),true,'切换显示补齐');
  }
 }
 requestDraw();
}
function changeKeyView(){
 $('profilePanel').hidden=$('keyView').value==='defense';
 updateKeyView();
 // Return focus so a hardware arrow won't be consumed by the selector.
 document.body.tabIndex=-1;document.body.focus({preventScroll:true});
}
function rows(){return session?measurements(session.segments,session.events,Number($('correction').value)||0):[];}
const fmt=(v,n=1)=>v===null||v===undefined?'—':v.toFixed(n);
function renderAnalysis(){
 $('segments').replaceChildren();const measured=rows();
 session.segments.forEach((s,i)=>{
  const tr=document.createElement('tr'),m=measured[i];
  const cell=()=>{const td=document.createElement('td');tr.append(td);return td;};
  let select=document.createElement('select');select.add(new Option('未标注口令',''));for(const k of analysisKeys())select.add(new Option(names[k],k));select.value=s.expected;select.onchange=()=>{s.expected=select.value;s.manual=true;renderAnalysis();};cell().append(select);
  for(const field of ['start','end']){const input=document.createElement('input');input.type='number';input.step='.001';input.min=0;input.max=session.duration;input.value=fmt(s[field],3);input.setAttribute('aria-label',`语音${i+1}${field==='start'?'开始':'结束'}秒`);input.onchange=()=>{s[field]=Number(input.value);s.manual=true;renderAnalysis();};cell().append(input);}
  select=document.createElement('select');select.add(new Option('无匹配',''));for(const e of session.events.filter(e=>e.type==='down'))select.add(new Option(`${fmt(e.t,3)}s · ${names[e.key]} · ${e.source==='screen'?'屏幕按钮':e.source==='demo'?'演示':'键盘'}`,String(e.id)));
  select.value=s.downId===null?'':String(s.downId);select.onchange=()=>{s.downId=select.value===''?null:Number(select.value);renderAnalysis();};cell().append(select);
  const down=cell();down.textContent=fmt(m.correctedMs);down.className=m.valid?'good':'bad';down.title=m.warnings.join('；')+(m.downMs!==null?` 原始延迟 ${fmt(m.downMs)}ms`:'');
  const up=cell();up.textContent=fmt(m.upMs);up.title=m.upSynthetic?'松键为失焦/停止补齐，不计入统计':'';
  let b=document.createElement('button');b.textContent='试听';b.onclick=()=>playSegment(s);const ops=cell();ops.append(b);b=document.createElement('button');b.textContent='删除';b.onclick=()=>{session.segments.splice(i,1);renderAnalysis();};ops.append(b);$('segments').append(tr);
 });
 const valid=measured.filter(v=>v.valid),downStats=stats(valid.map(v=>v.correctedMs)),upStats=stats(valid.map(v=>v.upMs));
 $('count').textContent=downStats.n+(session.demo?'（演示）':'');$('median').textContent=downStats.n?fmt(downStats.median)+' ms':'—';$('p90').textContent=downStats.n?fmt(downStats.p90)+' ms':'—';$('upMedian').textContent=upStats.n?fmt(upStats.median)+' ms':'—';
 $('perCommand').hidden=!session.keySet;
 if(!$('perCommand').hidden){
  $('perCommand').textContent=analysisKeys().map(key=>{
   const down=stats(valid.filter(v=>v.key===key).map(v=>v.correctedMs));
   return names[key]+'：'+(down.n?down.n+' 条 · 按下中位 '+fmt(down.median)+' ms':'暂无匹配');
  }).join('　｜　');
 }
 $('events').replaceChildren();for(const e of session.events){const tr=document.createElement('tr');for(const value of [fmt(e.t,3),names[e.key],e.type==='down'?'按下':'松开',e.source,e.reason||'']){const td=document.createElement('td');td.textContent=value;tr.append(td);}$('events').append(tr);}
 requestDraw();
}
function pcmSlice(start,end){
 const first=Math.max(0,Math.round(start*session.sampleRate)),last=Math.min(Math.round(end*session.sampleRate),chunks.reduce((s,c)=>s+c.length,0));
 const out=new Float32Array(Math.max(0,last-first));let offset=0,pos=0;for(const chunk of chunks){const a=Math.max(first-offset,0),b=Math.min(last-offset,chunk.length);if(b>a){out.set(chunk.subarray(a,b),pos);pos+=b-a;}offset+=chunk.length;if(offset>=last)break;}return out;
}
function playSegment(s){
 if(!(s.end>s.start))return;const pcm=pcmSlice(s.start,s.end);if(segmentUrl)URL.revokeObjectURL(segmentUrl);segmentUrl=URL.createObjectURL(new Blob([wav16([pcm],session.sampleRate)],{type:'audio/wav'}));$('playback').src=segmentUrl;$('playback').play().catch(e=>notice(e.message,true));
}
function view(){
 const live=phase==='recording'||phase==='stopping';
 const audioEnd=session?.duration??0;
 const eventEnd=session?.events.at(-1)?.t??0;
 // PCM arrives in blocks. Keep the live edge ahead of a new key event even between blocks.
 const liveEnd=phase==='recording'?Math.max(audioEnd,eventEnd,audioTime(performance.now())):Math.max(audioEnd,eventEnd);
 const duration=live?liveEnd+.04:(audioEnd||10);
 const span=$('window').value==='all'?Math.max(duration,1):Number($('window').value);
 const max=Math.max(0,duration-span);$('scroll').max=max;
 const start=live?max:Math.min(Number($('scroll').value),max);
 if(live)$('scroll').value=start;
 return {start,span,end:start+span,liveEnd};
}
function draw(){
 const canvas=$('timeline'),g=canvas.getContext('2d'),w=canvas.clientWidth,lanes=visibleKeys(),h=190+lanes.length*45,dpr=window.devicePixelRatio||1;
 if(canvas.style.height!==h+'px')canvas.style.height=h+'px';
 if(canvas.width!==Math.round(w*dpr)||canvas.height!==Math.round(h*dpr)){canvas.width=Math.round(w*dpr);canvas.height=Math.round(h*dpr);}
 g.setTransform(dpr,0,0,dpr,0,0);
 const left=60,right=w-15,v=view(),x=t=>left+(t-v.start)/v.span*(right-left);
 g.clearRect(0,0,w,h);g.fillStyle='#fafcfd';g.fillRect(0,0,w,h);g.font='13px system-ui';g.textBaseline='middle';
 const step=v.span<=2?.2:v.span<=10?1:v.span<=30?5:Math.max(1,Math.ceil(v.span/10));
 for(let t=Math.ceil(v.start/step)*step;t<=v.end;t+=step){g.strokeStyle='#e0e9ed';g.beginPath();g.moveTo(x(t),23);g.lineTo(x(t),h-18);g.stroke();g.fillStyle='#6c818b';g.fillText(t.toFixed(step<1?1:0)+'s',x(t)+3,12);}
 g.save();g.beginPath();g.rect(left,25,right-left,h-40);g.clip();
 const bins=session?.bins??[],maxPeak=Math.max(.02,...bins.filter(b=>b.t>=v.start&&b.t<=v.end).map(b=>b.peak));
 g.strokeStyle='#8eb9c3';for(const b of bins){if(b.t<v.start||b.t>v.end)continue;const a=Math.min(1,b.peak/maxPeak)*47;g.beginPath();g.moveTo(x(b.t),83-a);g.lineTo(x(b.t),83+a);g.stroke();}
 g.strokeStyle='#127e83';g.beginPath();let started=false;for(const b of bins){if(b.t<v.start||b.t>v.end)continue;const y=83-Math.min(1,b.rms/maxPeak)*47;started?g.lineTo(x(b.t),y):g.moveTo(x(b.t),y);started=true;}g.stroke();
 for(const s of session?.segments??[]){if(s.end<v.start||s.start>v.end)continue;g.fillStyle='#169b7025';g.fillRect(x(s.start),27,x(s.end)-x(s.start),115);g.strokeStyle='#169b7088';g.strokeRect(x(s.start),27,x(s.end)-x(s.start),115);}
 lanes.forEach((_,i)=>{const y=183+i*45;g.strokeStyle='#e3ebee';g.beginPath();g.moveTo(left,y+16);g.lineTo(right,y+16);g.stroke();});
 for(const p of pairs(session?.events??[])){
  const lane=lanes.indexOf(p.down.key),end=p.up?.t??v.liveEnd;
  if(lane<0||end<v.start||p.down.t>v.end)continue;
  const y=183+lane*45;g.fillStyle=p.down.source==='screen'?'#98a4ab':colors[p.down.key];
  g.fillRect(x(p.down.t),y-12,Math.max(3,x(end)-x(p.down.t)),25);g.fillStyle='#fff';
  g.fillText(p.down.source==='screen'?'鼠标':names[p.down.key],x(p.down.t)+5,y);
  if(p.up?.synthetic){g.setLineDash([3,3]);g.strokeStyle='#b83d30';g.beginPath();g.moveTo(x(end),y-18);g.lineTo(x(end),y+19);g.stroke();g.setLineDash([]);}
 }
 for(const m of session?.markers??[]){g.strokeStyle='#c55a4a';g.setLineDash([4,4]);g.beginPath();g.moveTo(x(m.t),25);g.lineTo(x(m.t),h-18);g.stroke();g.setLineDash([]);}
 if(drawDrag){g.fillStyle='#357ab022';g.fillRect(x(Math.min(drawDrag.start,drawDrag.end)),25,Math.abs(x(drawDrag.end)-x(drawDrag.start)),h-45);}
 g.restore();g.fillStyle='#58737d';g.fillText('音量',17,80);lanes.forEach((key,i)=>g.fillText(names[key],28,183+i*45));$('viewRange').textContent=fmt(v.start,1)+'–'+fmt(v.end,1)+'s';
 const t=session?.duration||0;$('elapsed').textContent=String(Math.floor(t/60)).padStart(2,'0')+':'+(t%60).toFixed(3).padStart(6,'0');
}
function timeAt(event){const r=$('timeline').getBoundingClientRect(),v=view(),px=event.clientX-r.left;return Math.max(0,Math.min(session.duration,v.start+(px-60)/(r.width-75)*v.span));}
$('timeline').onpointerdown=e=>{if(phase!=='stopped'||!session)return;drawDrag={start:timeAt(e),end:timeAt(e)};$('timeline').setPointerCapture(e.pointerId);requestDraw();};
$('timeline').onpointermove=e=>{if(drawDrag){drawDrag.end=timeAt(e);requestDraw();}};
$('timeline').onpointerup=e=>{if(!drawDrag)return;const start=Math.min(drawDrag.start,drawDrag.end),end=Math.max(drawDrag.start,drawDrag.end);drawDrag=null;
 requestDraw();
 if(end-start>=.03){const s={start,end,expected:'',downId:null,manual:true};session.segments.push(s);session.segments.sort((a,b)=>a.start-b.start);renderAnalysis();}
 else{const t=timeAt(e),s=session.segments.find(s=>s.start<=t&&t<=s.end);if(s)playSegment(s);}
};
function download(name,blob){const url=URL.createObjectURL(blob),a=document.createElement('a');a.href=url;a.download=name;a.click();setTimeout(()=>URL.revokeObjectURL(url),3000);}
function csv(){const columns=['index','start','end','expected','key','source','downTime','upTime','downMs','correctedMs','upMs','holdMs','valid','warnings'];const quote=v=>'"'+String(v??'').replaceAll('"','""')+'"';const text=[columns.map(quote).join(','),...rows().map(r=>columns.map(k=>quote(Array.isArray(r[k])?r[k].join(';'):r[k])).join(','))].join('\r\n');download('voicehid-latency.csv',new Blob(['\ufeff'+text],{type:'text/csv;charset=utf-8'}));}
async function history(){try{const list=await api('/api/sessions');$('history').replaceChildren(new Option('选择本机历史记录',''));for(const s of list)$('history').add(new Option(`${s.created.slice(0,19)} · ${s.duration.toFixed(1)}s${s.demo?' · 演示':''}`,s.id));}catch(e){notice(e.message,true);}}
function readWav(buffer){const v=new DataView(buffer);let p=12,sr=0,data=null;while(p+8<=v.byteLength){const name=String.fromCharCode(...new Uint8Array(buffer,p,4)),n=v.getUint32(p+4,true);if(name==='fmt '){if(v.getUint16(p+8,true)!==1||v.getUint16(p+10,true)!==1||v.getUint16(p+22,true)!==16)throw Error('WAV格式不支持');sr=v.getUint32(p+12,true);}if(name==='data'){data={offset:p+8,length:n};break;}p+=8+n+(n%2);}if(!data||!sr)throw Error('WAV文件无效');const pcm=new Float32Array(data.length/2);for(let i=0;i<pcm.length;i++)pcm[i]=v.getInt16(data.offset+i*2,true)/32768;return {pcm,sr};}
async function load(){
 const id=$('history').value;if(!id)return;
 try{const d=await api('/api/session?id='+id),r=await fetch('/api/audio?id='+id);if(!r.ok)throw Error('音频读取失败');const buffer=await r.arrayBuffer(),audio=readWav(buffer);session=d;session.audioSaved=true;chunks=[audio.pcm];held.clear();updatePad();phase='stopped';$('threshold').value=d.threshold??-35;$('correction').value=d.correctionMs??0;$('scroll').value=0;setAudio(new Blob([buffer],{type:'audio/wav'}));controls();renderAnalysis();$('saveState').textContent='已读取 · '+id.slice(0,8);notice('已读取历史记录。可继续调整边界和按键匹配，点击保存分析。');}catch(e){notice(e.message,true);}
}
function demo(){
 const sr=48000,duration=allKeys.length+1,pcm=new Float32Array(sr*duration),events=[],segments=[],delays=[.12,.16,.14,.18,.10,.15],releases=[.08,.10,.09,.11,.07,.12];
 allKeys.forEach((key,i)=>{const start=i+1,end=start+.3;for(let n=Math.round(start*sr);n<Math.round(end*sr);n++)pcm[n]=.15*Math.sin(2*Math.PI*(350+i*100)*n/sr);const id=i*2;events.push({id,key,type:'down',source:'demo',t:start+delays[i]},{id:id+1,key,type:'up',source:'demo',t:end+releases[i]});segments.push({start,end,expected:key,downId:id,manual:true});});
 const bins=[];for(let i=0;i<pcm.length;i+=480){let sum=0,peak=0;for(const x of pcm.subarray(i,i+480)){sum+=x*x;peak=Math.max(peak,Math.abs(x));}bins.push({t:i/sr,rms:Math.sqrt(sum/480),peak});}
 session={version:1,demo:true,keySet:'all',sampleRate:sr,duration,audioDuration:duration,bins,events,segments,markers:[],warnings:[],started:new Date().toISOString()};chunks=[pcm];phase='stopped';held.clear();$('correction').value=0;$('scroll').value=0;setAudio(new Blob([wav16(chunks,sr)],{type:'audio/wav'}));controls();renderAnalysis();$('saveState').textContent='演示数据 · 未保存';notice('这是合成演示，实际延时请用麦克风与板子测量。');
}
$('start').onclick=start;$('stop').onclick=stop;$('demo').onclick=demo;
$('full').onclick=()=>{$('playback').src=fullUrl;$('playback').play().catch(e=>notice(e.message,true));};
$('detect').onclick=()=>{session.segments=autoMatch(detectSpeech(session.bins,Number($('threshold').value)),session.events);renderAnalysis();notice('已按门限重新生成区间；请试听核对。此前区间编辑已被替换，尚未覆盖磁盘保存的记录。');};
$('match').onclick=()=>{autoMatch(session.segments,session.events);renderAnalysis();notice('已自动匹配，请逐项检查；自动匹配不能判断你实际说的是哪个字。');};
$('add').onclick=()=>{session.segments.push({start:0,end:Math.min(.3,session.duration),expected:'',downId:null,manual:true});renderAnalysis();};
$('save').onclick=()=>saveSession().catch(e=>notice(e.message,true));$('correction').onchange=renderAnalysis;$('load').onclick=load;
$('json').onclick=()=>download('voicehid-session.json',new Blob([JSON.stringify({...metadata(),measurements:rows()},null,2)],{type:'application/json'}));$('csv').onclick=csv;$('wav').onclick=()=>download('voicehid-microphone.wav',audioBlob);
window.addEventListener('beforeunload',e=>{if(['starting','recording','stopping'].includes(phase)){e.preventDefault();e.returnValue='';}});
$('window').onchange=requestDraw;$('scroll').oninput=requestDraw;
$('keyView').onchange=changeKeyView;
new ResizeObserver(requestDraw).observe($('timeline'));
updateKeyView();controls();devices().catch(()=>{});history();
