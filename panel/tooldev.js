// The spare boards the Advanced page's tools talk to (RF Sniffer, Switch 2 GATT). Each has its own USB link, so a
// tool and the panel's puck connection run side by side; what they must never do is take each other's device:
// the panel skips a tool board and a device a tool holds (protocol.js), a tool refuses the puck the panel uses.
export const SNIFFER_ID = { vendorId: 0x28DE, productId: 0x534E };
const held = new Map(); // USBDevice -> the ToolLink using it

export const isToolBoard = d => (d.vendorId === SNIFFER_ID.vendorId && d.productId === SNIFFER_ID.productId)
  || /GATT Probe/i.test(d.productName || "");
export const toolHolds = d => held.has(d);
// the user picked this device for the panel: the tool lets go of it
export async function toolRelease(d){ const l = held.get(d); if(l) await l.close(); }

function bulkInterface(d){
  for(const itf of d.configuration ? d.configuration.interfaces : []){
    const a = itf.alternate;
    if(a.interfaceClass !== 0xFF || a.interfaceSubClass === 0x5D) continue;
    let bin = 0, bout = 0;
    for(const e of a.endpoints) if(e.type !== "isochronous"){ if(e.direction === "in") bin = e.endpointNumber; else bout = e.endpointNumber; }
    if(bin && bout) return { ifNum: itf.interfaceNumber, epIn: bin, epOut: bout };
  }
  return null;
}

// {log(text), onData(Uint8Array), onState(connected)}
export class ToolLink {
  constructor(h){
    this.h = h; this.dev = null; this.epIn = 0; this.epOut = 0;
    if(navigator.usb) navigator.usb.addEventListener("disconnect", e => { if(e.device === this.dev) this.drop("device disconnected"); });
    else h.log("This browser has no WebUSB. Use Chrome or Edge over https or localhost.");
  }
  // the browser's picker, then open; inUse(d) = the panel has this device. True once connected.
  async connect(filters, inUse){
    let d;
    try{ d = await navigator.usb.requestDevice({ filters }); }
    catch(e){ if(e.name !== "NotFoundError") this.h.log("connect failed: " + e.message); return false; }
    if(inUse(d)){ this.h.log("The panel is connected to this device. Pick another board."); return false; }
    await this.close();
    held.set(d, this);
    try{
      await d.open();
      if(d.configuration === null) await d.selectConfiguration(1);
      const f = bulkInterface(d);
      if(!f) throw new Error("no WebUSB interface on this device");
      await d.claimInterface(f.ifNum);
      await d.controlTransferOut({ requestType: "class", recipient: "interface", request: 0x22, value: 0x01, index: f.ifNum });
      this.dev = d; this.epIn = f.epIn; this.epOut = f.epOut;
    }catch(e){
      held.delete(d);
      if(d.opened) d.close().catch(() => {});
      this.h.log("connect failed: " + e.message);
      return false;
    }
    this.h.onState(true);
    this.read(d);
    return true;
  }
  async read(d){
    while(this.dev === d){
      try{
        const r = await d.transferIn(this.epIn, 16384);
        if(r.status === "stall") await d.clearHalt("in", this.epIn);
        else if(r.data && r.data.byteLength) this.h.onData(new Uint8Array(r.data.buffer, r.data.byteOffset, r.data.byteLength));
      }catch(e){
        if(this.dev === d) await this.close("read stopped: " + e.message);
        return;
      }
    }
  }
  async send(...b){
    if(!this.dev) return false;
    try{ await this.dev.transferOut(this.epOut, new Uint8Array(b)); return true; }
    catch(e){ this.h.log("write err: " + e.message); return false; }
  }
  drop(why){
    const d = this.dev; if(!d) return null;
    this.dev = null; held.delete(d);
    if(why) this.h.log(why);
    this.h.onState(false);
    return d;
  }
  async close(why){ const d = this.drop(why); if(d) await d.close().catch(() => {}); }
}

export function saveText(name, text, type = "text/plain"){
  const a = document.createElement("a"), url = URL.createObjectURL(new Blob([text], { type }));
  a.href = url; a.download = name; a.click();
  setTimeout(() => URL.revokeObjectURL(url), 10000);
}
