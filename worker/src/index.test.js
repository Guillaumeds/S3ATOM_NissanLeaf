import { test } from 'node:test';
import assert from 'node:assert/strict';
import { parseLogUpload, parseReport, updateWanted, parseKeys } from './index.js';

test('accepts a report', () => {
  const r = parseReport(JSON.stringify({ device: 'leaf-logger', fw: '1', gps: { sats: 3 } }));
  assert.equal(r.gps.sats, 3);
});
test('rejects bad input', () => {
  for (const b of ['', 'x', '[]', '{}', JSON.stringify({ device: 'Bad Name' }), 'x'.repeat(20000)])
    assert.throws(() => parseReport(b));
});

test('update flag', () => {
  assert.equal(updateWanted('2026.12.11.17', '2026.12.11.19'), true);
  assert.equal(updateWanted('2026.12.11.19', '2026.12.11.19'), false);
  assert.equal(updateWanted('2026.12.11.19', null), false);
  assert.equal(updateWanted('0.0.0-dev', '2026.12.11.19'), false);
});

function logFile(size = 64, fileId = 0xdeadbeef) {
  const b = new Uint8Array(size);
  b.set(new TextEncoder().encode('LEAFLOG1'));
  const v = new DataView(b.buffer);
  v.setUint32(8, fileId, true);
  v.setUint32(12, 1234, true);
  v.setUint32(16, 1797000000, true);
  v.setUint32(20, 42, true);
  return b.buffer;
}
const params = (o) => new URLSearchParams(o);

test('log upload: header and key', () => {
  const f = parseLogUpload(params({ device: 'leaf-logger', seq: '123', size: '64' }), logFile());
  assert.equal(f.key, 'leaf-logger/0000123-deadbeef.bin');
  assert.equal(f.start_unix, 1797000000);
  assert.equal(f.boot_id, 42);
  assert.equal(f.size, 64);
});
test('log upload: rejects bad input', () => {
  const ok = { device: 'leaf-logger', seq: '1', size: '64' };
  assert.throws(() => parseLogUpload(params({ ...ok, size: '65' }), logFile()));       // short body
  assert.throws(() => parseLogUpload(params({ ...ok, device: 'Bad' }), logFile()));
  assert.throws(() => parseLogUpload(params({ ...ok, seq: '0' }), logFile()));
  assert.throws(() => parseLogUpload(params(ok), new Uint8Array(64).buffer));          // no magic
  assert.throws(() => parseLogUpload(params({ ...ok, size: '9000000' }), logFile(9000000)));
});
test('reading keys', () => {
  assert.deepEqual(parseKeys('tyre_fl_psi, climate_kw'), ['tyre_fl_psi', 'climate_kw']);
  assert.throws(() => parseKeys(''));
  assert.throws(() => parseKeys('a"b'));
  assert.throws(() => parseKeys(Array(21).fill('k').join(',')));
});
