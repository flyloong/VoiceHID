import vm from 'node:vm';import fs from 'node:fs';import assert from 'node:assert/strict';
const messages=[];let Processor;
const sandbox={AudioWorkletProcessor:class{constructor(){this.port={postMessage:m=>messages.push(m)}}},Float32Array,currentFrame:1000,registerProcessor:(name,type)=>{Processor=type;}};
vm.createContext(sandbox);vm.runInContext(fs.readFileSync(new URL('./processor.js',import.meta.url),'utf8'),sandbox);
const p=new Processor();p.port.onmessage({data:'begin'});
for(let i=0;i<11;i++){sandbox.currentFrame=1000+i*128;const output=new Float32Array(128).fill(1);p.process([[new Float32Array(128).fill(i/20)]],[[output]]);assert(output.every(x=>x===0));}
p.port.onmessage({data:'end'});
assert.equal(messages[0].frame,1000);assert.equal(messages[0].pcm.length,1024);assert.equal(messages[1].frame,2024);assert.equal(messages[1].pcm.length,384);assert.equal(messages[2].kind,'ended');
p.port.onmessage({data:'begin'});sandbox.currentFrame=5000;p.process([[new Float32Array(128)]],[[new Float32Array(128)]]);p.port.onmessage({data:'end'});assert.equal(messages[3].frame,5000);assert.equal(messages[3].pcm.length,128);
console.log('PASS AudioWorklet chunk timestamps, contiguous samples, silent output, stop flush, restart');
