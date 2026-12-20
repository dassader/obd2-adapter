const { test } = require('node:test');
const { once } = require('node:events');
const assert = require('node:assert/strict');
const { WebSocket } = require('ws');
const { bridge } = require('./remote.cjs');

async function connect(url) {
    const ws = new WebSocket(url);
    await once(ws, 'open');
    return ws;
}
test('Only the LAN can issue commands. Disconnect resets both ends.', { timeout: 5000 }, async t => {
    const server = await bridge({ host: '127.0.0.1', port: 0, tunnelPort: 0 });
    t.after(server.close);
    const lan = 'ws://127.0.0.1:' + server.port;
    const ingress = 'ws://127.0.0.1:' + server.tunnelPort;
    await assert.rejects(connect(lan + '/ws'), /503/);
    await assert.rejects(connect(ingress + '/adapter'), /404/);
    const adapter = await connect(ingress + server.path);
    await assert.rejects(connect(ingress + '/ws'), /404/);
    await assert.rejects(connect(lan + '/adapter'), /503/);
    const client = await connect(lan + '/ws');
    await assert.rejects(connect(lan + '/ws'), /503/);
    const command = once(adapter, 'message');
    client.send('ATI\r');
    assert.deepEqual(await command, [Buffer.from('ATI\r'), false]);
    const reply = once(client, 'message');
    adapter.send(Buffer.from('ESP32\r\r>'));
    assert.deepEqual(await reply, [Buffer.from('ESP32\r\r>'), true]);
    const reset = once(adapter, 'close');
    client.close();
    await reset;
    const next = await connect(lan + '/adapter');
    const other = await connect(lan + '/ws');
    const end = once(other, 'close');
    next.close();
    await end;
});
