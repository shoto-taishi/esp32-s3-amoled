// Lets the emulator's serial ports behave like connections: a marker closes and reopens them.
const net = require('net'), MARK = Buffer.from('\x01\xfe#HANGUP#\xfe\x01', 'latin1'), HELLO = Buffer.from('\x01\xfe#GREETS#\xfe\x01', 'latin1');
net.createServer((s) => {
  let up = null, held = Buffer.alloc(0);
  const dial = () => { const u = net.connect(Number(process.env.PORT) || 8099, '127.0.0.1'); up = u; u.on('data', (d) => { if (up === u) s.write(d); }); u.on('error', () => {}); u.on('close', () => { if (up === u) { up = null; s.write(MARK); } }); };
  s.on('data', (d) => {
    held = Buffer.concat([held, d]);
    for (let i; (i = held.indexOf(MARK)) >= 0;) { if (i && up) up.write(held.subarray(0, i)); held = held.subarray(i + MARK.length); const o = up; up = null; if (o) o.destroy(); s.write(HELLO); dial(); }
    let keep = 0; for (let k = 1; k < MARK.length && k <= held.length; k++) if (held.subarray(held.length - k).equals(MARK.subarray(0, k))) keep = k;
    const out = held.subarray(0, held.length - keep); held = held.subarray(held.length - keep); if (out.length && up) up.write(out);
  });
  s.on('error', () => {});
}).listen(Number(process.env.LINK) || 8097);
