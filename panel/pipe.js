// One owner for the bulk pipe. Every exchange with the puck (a command and the replies it reads) runs as one
// transaction, first come first served, so two can never interleave and nothing sends "anyway". Every transfer
// inside one is bounded (protocol.js), so a lost reply or a hung transfer ends the transaction, not the queue.
// A transaction must not await another one: code that runs inside one calls send() / readFrame() directly.
export const STALE = "the device changed";
let tail = Promise.resolve(), pending = 0, epoch = 0, running = null;

// queued or running
export const pipeBusy = () => pending > 0;
// a new or a lost connection: queued work is dropped, and the running transaction's next transfer throws
export const pipeReset = () => { epoch++; };
export const pipeStale = () => running !== null && running !== epoch;

// fn's result, or null when the connection it was queued for is gone.
export function transact(fn){
  const mine = epoch;
  pending++;
  const run = tail.then(async () => {
    if(mine !== epoch) return null;
    running = mine;
    try{ return await fn(); }
    catch(e){ if(mine !== epoch) return null; throw e; }
    finally{ running = null; }
  }).finally(() => { pending--; });
  tail = run.catch(() => {});
  return run;
}
