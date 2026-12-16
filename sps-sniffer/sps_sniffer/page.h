// The phone page served at http://192.168.4.1. It polls the board for new log
// lines, decodes diagnostic messages the same way sps_log.py does, and offers
// notes, a new run and a log download.
#pragma once

static const char PAGE[] = R"HTML(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>SPS sniffer</title>
<style>
body{font-family:-apple-system,system-ui,sans-serif;margin:0;background:#111;color:#eee}
header{position:sticky;top:0;background:#222;padding:8px;display:flex;flex-wrap:wrap;gap:6px}
input{flex:1;min-width:9em;font-size:16px;padding:6px}
button{font-size:16px;padding:6px 10px}
#status{width:100%;font-size:13px;color:#aaa}
#out{font:12px ui-monospace,Menlo,monospace;padding:8px}
#out div{white-space:pre-wrap;word-break:break-all;margin-bottom:2px}
.note{color:#fc6;margin-top:8px}.info{color:#888}.req{color:#8cf}.res{color:#9e9}.bad{color:#f88}
</style></head><body>
<header>
<input id="note" placeholder="Note, e.g. setting 2 run 1">
<button onclick="addNote()">Add note</button>
<button onclick="newRun()">New run</button>
<button onclick="location.href='/log'">Download</button>
<div id="status">Connecting...</div>
</header>
<div id="out"></div>
<script>
const SVC={0x10:"DiagnosticSessionControl",0x11:"ECUReset",0x14:"ClearDTCs",0x19:"ReadDTCs",
0x22:"ReadDataByIdentifier",0x23:"ReadMemoryByAddress",0x27:"SecurityAccess",0x28:"CommunicationControl",
0x2C:"DynamicallyDefineDataIdentifier",0x2E:"WriteDataByIdentifier",0x2F:"IOControlByIdentifier",
0x31:"RoutineControl",0x34:"RequestDownload",0x35:"RequestUpload",0x36:"TransferData",
0x37:"RequestTransferExit",0x3D:"WriteMemoryByAddress",0x3E:"TesterPresent",0x85:"ControlDTCSetting"};
const NRC={0x10:"generalReject",0x11:"serviceNotSupported",0x12:"subFunctionNotSupported",
0x13:"incorrectLength",0x22:"conditionsNotCorrect",0x24:"requestSequenceError",0x31:"requestOutOfRange",
0x33:"securityAccessDenied",0x35:"invalidKey",0x36:"exceededNumberOfAttempts",
0x37:"requiredTimeDelayNotExpired",0x78:"responsePending",0x7E:"subFunctionNotSupportedInActiveSession",
0x7F:"serviceNotSupportedInActiveSession"};
const DID={0xF187:"spare part number",0xF189:"software version",0xF18C:"ECU serial number",0xF190:"VIN",
0xF191:"hardware number",0xF197:"system name",0xF1A3:"hardware version"};
const IDS={0x7DF:"to all",0x7E0:"to engine",0x7E8:"from engine",0x7E1:"to gearbox",0x7E9:"from gearbox"};
const hex=(n,w=2)=>n.toString(16).toUpperCase().padStart(w,"0");
const out=document.getElementById("out"),statusEl=document.getElementById("status"),
      noteEl=document.getElementById("note");
let run=0,next=0,pending={},t0=null;

// Show bytes as text too when they are all printable (VINs, part numbers).
function asText(b){return b.length&&b.every(c=>c>=32&&c<127)?' "'+String.fromCharCode(...b)+'"':"";}

function describe(p){
  if(!p.length)return"";
  if(p[0]==0x7F&&p.length>=3)
    return"REFUSED "+(SVC[p[1]]||"service "+hex(p[1]))+": "+(NRC[p[2]]||"code "+hex(p[2]));
  let sid=p[0],label;
  if(SVC[sid])label=SVC[sid];
  else if(SVC[sid-0x40]){sid-=0x40;label=SVC[sid]+" OK";}
  else return"(not a standard UDS service)";
  const r=p.slice(1);
  if((sid==0x22||sid==0x2E)&&r.length>=2){
    const d=r[0]<<8|r[1];
    label+=" "+hex(d,4)+(DID[d]?" ("+DID[d]+")":"")+asText(r.slice(2));
  }else if(sid==0x10&&r.length)label+=" "+({1:"default",2:"programming",3:"extended"}[r[0]]||hex(r[0]));
  else if(sid==0x27&&r.length)label+=r[0]%2?" request seed":" send key";
  else if(sid==0x31&&r.length>=3)
    label+=" "+({1:"start",2:"stop",3:"results"}[r[0]]||hex(r[0]))+" routine "+hex(r[1]<<8|r[2],4);
  return label;
}

function show(cls,s){const d=document.createElement("div");d.className=cls;d.textContent=s;out.appendChild(d);}

function stamp(ms,id){
  if(t0===null)t0=ms;
  return((ms-t0)/1000).toFixed(3).padStart(8)+"  "+hex(id,3)+" "+(IDS[id]||"").padEnd(12)+" ";
}

// One log line. Diagnostic IDs (0x700-0x7FF) are reassembled from ISO-TP frames.
function handle(line){
  if(line.startsWith("#")){show(line.startsWith("# note")?"note":"info",line);return;}
  const f=line.trim().split(/\s+/);
  if(f.length<3)return;
  const ms=+f[0],id=parseInt(f[1],16),d=f.slice(3,3+(+f[2])).map(x=>parseInt(x,16));
  if(isNaN(ms)||isNaN(id)||d.some(isNaN))return;
  if(id<0x700||id>0x7FF||!d.length){show("info",stamp(ms,id)+d.map(b=>hex(b)).join(" ")+"  (raw frame)");return;}
  const kind=d[0]>>4;let p=null,start=ms;
  if(kind==0)p=d.slice(1,1+(d[0]&15));
  else if(kind==1&&d.length>=2)pending[id]={ms,len:(d[0]&15)<<8|d[1],buf:d.slice(2)};
  else if(kind==2&&pending[id]){
    const q=pending[id];q.buf=q.buf.concat(d.slice(1));
    if(q.buf.length>=q.len){p=q.buf.slice(0,q.len);start=q.ms;delete pending[id];}
  }
  if(!p)return;  // part of a longer message, or flow control
  const desc=describe(p);
  const cls=desc.startsWith("REFUSED")?"bad":(p.length&&p[0]&0x40)?"res":"req";
  show(cls,stamp(start,id)+p.map(b=>hex(b)).join(" ")+"  "+desc);
}

async function poll(){
  try{
    const r=await fetch(`/lines?run=${run}&from=${next}`);
    const lines=(await r.text()).split("\n");
    const [newRun,upTo,full]=lines.shift().split(" ").map(Number);
    const atBottom=innerHeight+scrollY>=document.body.scrollHeight-60;
    if(newRun!==run){run=newRun;pending={};t0=null;out.textContent="";}
    for(const l of lines)if(l)handle(l);
    next=upTo;
    if(atBottom)scrollTo(0,document.body.scrollHeight);
    statusEl.textContent="Run "+run+" - "+next+" lines"+(full?" - MEMORY FULL: download, then New run":"");
  }catch(e){statusEl.textContent="Not connected to the board";}
  setTimeout(poll,700);
}

async function addNote(){
  const v=noteEl.value.trim();if(!v)return;
  await fetch("/note",{method:"POST",headers:{"Content-Type":"application/x-www-form-urlencoded"},
    body:"text="+encodeURIComponent(v)});
  noteEl.value="";
}

async function newRun(){
  if(confirm("Clear the log and start a new run? Download it first if you want to keep it."))
    await fetch("/new-run",{method:"POST"});
}

poll();
</script>
</body></html>
)HTML";
