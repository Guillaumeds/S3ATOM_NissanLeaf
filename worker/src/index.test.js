import { test } from 'node:test';
import assert from 'node:assert/strict';
import { parseReport, updateWanted } from './index.js';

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
