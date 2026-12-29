// Stand-in for OpenRouter: checks each request against the documented shape.
const http = require('http');
const log = [];
let kill = false;
const PCM = (n) => { const b = Buffer.alloc(n * 2); for (let i = 0; i < n; i++) b.writeInt16LE(Math.round(9000 * Math.sin(i * 0.11)), i * 2); return b; };
const fail = (res, code, message) => { res.writeHead(code, { 'Content-Type': 'application/json' }); res.end(JSON.stringify({ error: { code, message } })); };
const gens = {}; let made = 0;
const generation = (cost) => { const id = `gen-${++made}-aB3`; gens[id] = { at: Date.now(), cost }; return id; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const server = http.createServer(async (req, res) => {
  const parts = []; for await (const c of req) parts.push(c);
  const body = Buffer.concat(parts);
  if (req.url === '/lives') { res.end(JSON.stringify(lives.map((l) => ({ ...l, types: l.types.filter((t) => t !== 'input_audio_buffer.append') })))); return; }
  if (req.url === '/log') { res.end(JSON.stringify(log)); return; }
  if (req.url === '/echo') { res.setHeader('Content-Type', 'application/json'); return res.end(JSON.stringify(req.headers)); }
  // GitHub, for updates: files from the folder UPDATES. CUT breaks the line after that many bytes, the first time.
  if (req.url.startsWith('/shoto-taishi/')) {
    const file = process.env.UPDATES && require('path').join(process.env.UPDATES, require('path').basename(req.url));
    console.log(`github ${req.url} ${req.headers.range || ''}`);
    if (req.headers.authorization) return fail(res, 400, 'the key went to GitHub');
    if (!file || !require('fs').existsSync(file)) return fail(res, 404, 'Not Found');
    const all = require('fs').readFileSync(file), at = req.headers.range ? Number(req.headers.range.match(/bytes=(\d+)-/)[1]) : 0;
    res.writeHead(at ? 206 : 200, { 'Content-Type': 'text/plain', 'Content-Length': all.length - at });
    const cut = !at && all.length > 1e5 && Number(process.env.CUT);
    if (cut) { for (let i = 0; i < cut; i += 4096) { res.write(all.subarray(i, i + 4096)); await sleep(20); } req.socket.destroy(); return; }
    for (let i = at; i < all.length && !req.socket.destroyed; i += 4096) { res.write(all.subarray(i, i + 4096)); if (all.length > 1e5) await sleep(20); }   // the emulator's serial port cannot say stop
    return res.end();
  }
  if (req.headers.authorization !== 'Bearer sk-or-test' && req.headers.authorization !== 'Bearer sk-or-hk') return fail(res, 401, 'No auth credentials found');
  if (body.length !== Number(req.headers['content-length'] || 0)) return fail(res, 400, 'length');
  // What a request cost: like the real one, it does not know at once.
  if (req.url.startsWith('/api/v1/generation?id=')) {
    const id = decodeURIComponent(req.url.split('=')[1]), g = gens[id];
    if (!g || Date.now() - g.at < 400) return fail(res, 404, 'Generation not found');
    res.setHeader('Content-Type', 'application/json'); return res.end(JSON.stringify({ data: { id, total_cost: g.cost, usage: g.cost, api_type: 'completions' } }));
  }
  if (req.url === '/api/v1/key') { res.setHeader('Content-Type', 'application/json'); return res.end('{"data":{"label":"x"}}'); }
  let j; try { j = JSON.parse(body); } catch (e) { return fail(res, 400, 'bad json ' + e.message); }
  // From Hong Kong: whatever OpenAI, Google and Anthropic make is closed.
  const closed = (m) => (process.env.HK || String(req.headers.authorization).endsWith('hk')) && /^(openai|google|anthropic)\//.test(m);
  if (j.models) { if (j.models.length > 3 || new Set(j.models).size !== j.models.length) return fail(res, 400, 'models'); j.model = j.models.find((m) => !closed(m) && m !== 'none/none' && !(process.env.STRICT)) || j.models[0]; if (process.env.STRICT && j.models.some(closed)) return fail(res, 403, 'This model is not available in your region.'); }
  log.push({ url: req.url, port: req.socket.remotePort, model: j.model, voice: j.voice, input: j.input, instructions: j.instructions });
  if (closed(j.model)) return fail(res, 403, 'This model is not available in your region.');
  if (req.url === '/api/v1/audio/transcriptions') {
    if (j.model === 'gone/asr') return fail(res, 404, 'No endpoints found');
    const w = Buffer.from(j.input_audio.data, 'base64');
    if (w.toString('latin1', 0, 4) !== 'RIFF' || w.readUInt32LE(24) !== 16000 || w.readUInt32LE(40) !== w.length - 44 || w.readUInt32LE(4) !== w.length - 8) return fail(res, 400, 'bad wav');
    let sum = 0; for (let i = 44; i < w.length; i += 2) sum = (sum + w.readInt16LE(i) + 65536) % 65521;
    res.setHeader('Content-Type', 'application/json');
    return res.end(JSON.stringify({ text: `${j.model.startsWith('qwen/') ? 'language Cantonese<asr_text>' : ''} samples ${(w.length - 44) / 2} sum ${sum}`, usage: { seconds: 1, cost: 0.00002 } }));
  }
  if (req.url === '/api/v1/chat/completions') {
    if (j.model === 'none/none') return fail(res, 404, 'No endpoints found for none/none.');
    if (!j.stream && j.max_tokens === 16) { res.setHeader('Content-Type', 'application/json'); return res.end('{"choices":[{"message":{"content":"OK"}}]}'); }
    if (!j.provider || j.provider.sort !== 'latency') return fail(res, 400, 'sort');
    if (!j.stream || j.messages[0].role !== 'system') return fail(res, 400, 'shape');
    const gen = generation(0.0004);
    res.writeHead(200, { 'Content-Type': 'text/event-stream' });
    res.write(': OPENROUTER PROCESSING\n\n');
    const last = j.messages[j.messages.length - 1].content;
    if (last === 'midfail') { res.write('data: {"error":{"code":502,"message":"Provider disconnected"},"choices":[{"delta":{"content":""},"finish_reason":"error"}]}\n\n'); return res.end('data: [DONE]\n\n'); }
    if (last === 'slow') { for (let i = 0; i < 50; i++) { res.write(`data: {"id":"${gen}","choices":[{"delta":{"content":"word "}}]}\n\n`); await sleep(100); } return res.end(); }
    if (j.messages[0].role === 'system' && !j.messages[0].content.includes('Hong Kong Cantonese')) return fail(res, 400, 'no language rule');
    const canto = process.env.CANTO && '梗係可以啦！你想去邊度食嘢呀？我諗住去旺角食雲吞麵，之後再飲杯凍檸茶，你話好唔好？𨋢門口等啦。';
    const text = canto || `You said: "${last}" (${j.messages.length}). That is 3.5 times nicer than **expected**, naïve café! Ünïcode 日本語 too.\nBye.`;
    const all = Buffer.from([...text.match(/.{1,5}/gsu)].map((t) => 'data: ' + JSON.stringify({ choices: [{ delta: { content: t } }] }) + '\r\n\r\n').join('') + 'data: ' + JSON.stringify({ id: gen, choices: [{ delta: { content: '' }, finish_reason: 'stop' }], usage: { prompt_tokens: 600 * j.messages.length, completion_tokens: 40, total_tokens: 1, cost: 0.0004 } }) + '\n\ndata: [DONE]\n\n');
    for (let i = 0; i < all.length; i += 37) { res.write(all.subarray(i, i + 37)); if (i % 5 === 0) await sleep(1); }  // cuts inside characters
    return res.end();
  }
  if (req.url === '/api/v1/audio/speech') {
    if (j.response_format !== 'pcm' || !j.voice || !j.input) return fail(res, 400, 'shape');
    if (j.model.startsWith('gone/')) return fail(res, 404, 'No endpoints found');
    if (j.model === 'wav/x') { const p = PCM(24000), w = Buffer.alloc(56 + p.length); w.write('RIFF'); w.write('WAVEfmt ', 8); w.writeUInt32LE(16, 16); w.writeUInt16LE(1, 20); w.writeUInt16LE(1, 22); w.writeUInt32LE(24000, 24); w.writeUInt16LE(16, 34); w.write('LIST', 36); w.writeUInt32LE(4, 40); w.write('data', 48); p.copy(w, 56); res.writeHead(200, { 'Content-Type': 'audio/wav' }); return res.end(w); }
    res.setHeader('X-Generation-Id', generation(0.0008));
    const rate = j.model.startsWith('rate/') ? 16000 : 24000;
    res.writeHead(200, { 'Content-Type': j.model === 'mp3/x' ? 'audio/mpeg' : rate === 24000 ? 'audio/pcm' : 'audio/pcm;rate=16000;channels=1' });
    const p = PCM(rate); for (let i = 0; i < p.length; i += 4097) { res.write(p.subarray(i, i + 4097)); await sleep(1); }   // odd pieces
    res.end();
    if (j.input === 'then drop') res.on('finish', () => setTimeout(() => req.socket.destroy(), 30));
    return;
  }
  fail(res, 404, 'path');
});
// The Realtime API: a small WebSocket server that hears speech by loudness.
const crypto = require('crypto');
const lives = [];
server.on('upgrade', (req, sock) => {
  const u = new URL(req.url, 'http://x'), model = u.searchParams.get('model');
  const refuse = (code, message) => { const b = JSON.stringify({ error: { code, message } }); sock.end(`HTTP/1.1 ${code} No\r\nContent-Type: application/json\r\nContent-Length: ${Buffer.byteLength(b)}\r\n\r\n${b}`); };
  if (u.pathname !== '/api/alpha/realtime' || req.headers.authorization !== 'Bearer sk-or-test' || req.headers['sec-websocket-version'] !== '13' || Buffer.from(req.headers['sec-websocket-key'], 'base64').length !== 16) return refuse(400, 'bad upgrade');
  if (model === 'gone/live' || process.env.NOLIVE) return refuse(403, 'Realtime is not enabled for this key.');
  if (process.env.HK && /^(openai|google)/.test(model)) return refuse(403, 'This model is not available in your region.');
  if (model === 'poor/live') return refuse(402, 'x');
  sock.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ' + crypto.createHash('sha1').update(req.headers['sec-websocket-key'] + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64') + '\r\n\r\n');
  const me = { model, types: [], samples: 0, session: null, truncate: null, pongs: 0 }; lives.push(me);
  const raw = (op, b, fin = true) => { const h = b.length < 126 ? Buffer.from([(fin ? 128 : 0) | op, b.length]) : b.length < 65536 ? Buffer.from([(fin ? 128 : 0) | op, 126, b.length >> 8, b.length & 255]) : (() => { const x = Buffer.alloc(10); x[0] = (fin ? 128 : 0) | op; x[1] = 127; x.writeUInt32BE(b.length, 6); return x; })(); if (!sock.destroyed) sock.write(Buffer.concat([h, b])); };
  const say = (o) => { const b = Buffer.from(JSON.stringify(o)); if (b.length > 5000) { raw(1, b.subarray(0, 3000), false); raw(9, Buffer.from('hey')); raw(0, b.subarray(3000)); } else raw(1, b); };   // split, with a ping in between
  const drop = (code, why) => { raw(8, Buffer.concat([Buffer.from([code >> 8, code & 255]), Buffer.from(why)])); sock.end(); };
  let talking = false, loud = 0, quiet = 0, reply = 0, active = false, turns = 0;
  const answer = async () => {
    const id = ++reply; active = true; turns++;
    say({ type: 'response.created', response: { id: 'r' + id } });
    await sleep(300);
    const text = process.env.CANTO ? '梗係可以啦！你想去邊度食嘢呀？我諗住去旺角食雲吞麵，之後再飲杯凍檸茶，你話好唔好？' : 'Sure, here is a live answer that goes on for a little while. It has a second sentence too, so captions move.';
    const secs = 6, words = [...text.match(/.{1,6}/gsu)];
    for (let i = 0; i < 30 && active && id === reply; i++) {
      if (words.length) say({ type: 'response.output_audio_transcript.delta', response_id: 'r' + id, item_id: 'i' + id, delta: words.splice(0, 2).join('') });
      say({ type: 'response.output_audio.delta', response_id: 'r' + id, item_id: 'i' + id, content_index: 0, delta: PCM(24000 * secs / 30).toString('base64') });
      await sleep(60);
    }
    if (active && id === reply) { active = false; say({ type: 'openrouter.session.cost', cost_dollars: 0.02 * turns, duration_ms: 1 }); say({ type: 'response.done', response: { id: 'r' + id, status: 'completed', usage: { total_tokens: 1500 * turns, input_tokens: 1400 * turns, output_tokens: 100 * turns } } }); if (model === 'drop/live') drop(1012, 'server_restart'); }
  };
  const cancel = () => { if (active) { active = false; say({ type: 'response.done', response: { id: 'r' + reply, status: 'cancelled' } }); } };
  const on = (j) => {
    me.types.push(j.type);
    if (j.type === 'session.update') {
      me.session = j.session;
      if (j.session.type !== 'realtime' || !j.session.instructions.includes('Hong Kong Cantonese')) return drop(1008, 'shape');
      if (model === 'picky/live' && j.session.audio) return drop(1008, 'client_frame_rejected');
      if (model.startsWith('openai/') && j.session.audio && 'transcription' in j.session.audio.input) return say({ type: 'error', error: { code: 'unsupported_option', message: 'transcription' } });
      return say({ type: 'session.updated', session: {} });
    }
    if (j.type === 'response.cancel') return cancel();
    if (j.type === 'conversation.item.truncate') { me.truncate = j; return; }
    if (j.type !== 'input_audio_buffer.append') return say({ type: 'error', error: { code: 'unknown', message: j.type } });
    const p = Buffer.from(j.audio, 'base64'); if (p.length % 2) return drop(1008, 'odd');
    let e = 0; for (let i = 0; i < p.length; i += 2) e += p.readInt16LE(i) ** 2;
    const n = p.length / 2, rms = Math.sqrt(e / n), ms = n / 24; me.samples += n;
    if (rms > 1200) { loud += ms; quiet = 0; } else { quiet += ms; if (!talking) loud = 0; }
    if (!talking && loud >= 80) { talking = true; cancel(); say({ type: 'input_audio_buffer.speech_started' }); }
    if (talking && quiet >= ((me.session.audio && me.session.audio.input.turn_detection.silence_duration_ms) || 500)) { talking = false; loud = 0; say({ type: 'input_audio_buffer.speech_stopped' }); if (j && me.session.audio && me.session.audio.input.transcription) say({ type: 'conversation.item.input_audio_transcription.completed', transcript: 'What the caller said' }); answer(); }
  };
  let held = Buffer.alloc(0);
  sock.on('data', (d) => {
    held = Buffer.concat([held, d]);
    while (held.length >= 6) {
      let n = held[1] & 127, h = 2; if (!(held[1] & 128)) return drop(1002, 'unmasked');
      if (n === 126) { if (held.length < 8) return; n = held.readUInt16BE(2); h = 4; } else if (n === 127) { if (held.length < 14) return; n = held.readUInt32BE(6); h = 10; }
      if (held.length < h + 4 + n) return;
      const m = held.subarray(h, h + 4), b = Buffer.from(held.subarray(h + 4, h + 4 + n)); for (let i = 0; i < n; i++) b[i] ^= m[i & 3];
      const op = held[0] & 15; held = held.subarray(h + 4 + n);
      if (op === 8) { me.closed = true; sock.end(); return; }
      if (op === 10) { if (b.toString() === 'hey') me.pongs++; continue; }
      if (op === 1) { try { on(JSON.parse(b)); } catch (e) { me.bad = String(e); drop(1008, 'json'); } }
    }
  });
  sock.on('error', () => {}); sock.on('close', () => { active = false; });
  say({ type: 'session.created', session: { type: 'realtime' } });
});
server.listen(Number(process.env.PORT) || 8099, () => console.log('up'));
