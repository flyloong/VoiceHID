class CaptureProcessor extends AudioWorkletProcessor{
 constructor(){super();this.recording=false;this.buffer=new Float32Array(1024);this.used=0;this.frame=0;
  this.port.onmessage=e=>{if(e.data==='begin'){this.recording=true;this.used=0;this.frame=0;}if(e.data==='end'){this.flush();this.recording=false;this.port.postMessage({kind:'ended'});}};
 }
 flush(){if(!this.used)return;const pcm=this.buffer.slice(0,this.used);this.port.postMessage({kind:'pcm',frame:this.frame,pcm},[pcm.buffer]);this.used=0;}
 process(inputs,outputs){
  const input=inputs[0]?.[0];for(const output of outputs)for(const channel of output)channel.fill(0);
  if(input&&this.recording){for(let i=0;i<input.length;i++){if(!this.used)this.frame=currentFrame+i;this.buffer[this.used++]=input[i];if(this.used===1024)this.flush();}}
  return true;
 }
}
registerProcessor('latency-capture',CaptureProcessor);
