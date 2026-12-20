// The tunnel reaches only the adapter side. Command clients connect on the LAN.
const { spawn } = require('node:child_process');
const { randomBytes } = require('node:crypto');
const { once } = require('node:events');
const { createServer } = require('node:http');
const { networkInterfaces } = require('node:os');
const { createInterface } = require('node:readline');
const { WebSocket, WebSocketServer } = require('ws');

async function bridge({
    host = '0.0.0.0', port = 35001, tunnelPort = 35002, tunnelHost = '127.0.0.1', log = () => {},
    path = '/adapter/' + randomBytes(16).toString('hex'),
} = {}) {
    const sockets = new WebSocketServer({ noServer: true, maxPayload: 4096 });
    let adapter;
    let client;
    if (!/^\/adapter\/[a-zA-Z0-9_-]{1,100}$/.test(path)) {
        throw Error('Expected a tunnel path like /adapter/garage.');
    }

    function attach(ws, isAdapter) {
        if (isAdapter) adapter = ws;
        else client = ws;
        const role = isAdapter ? 'Adapter' : 'Client';
        log(role + ' connected');
        ws.alive = true;
        ws.on('pong', () => { ws.alive = true; });
        ws.on('error', () => ws.terminate());
        ws.on('message', (data, binary) => {
            const peer = isAdapter ? client : adapter;
            if (!peer || peer.readyState !== WebSocket.OPEN || peer.bufferedAmount > 65536) {
                ws.terminate();
                return;
            }
            peer.send(data, { binary });
        });
        // Reset the whole session on either disconnect. Never queue commands or
        // hand a partial line, active monitor or periodic sender to another user.
        ws.on('close', () => {
            log(role + ' disconnected');
            if (isAdapter) adapter = undefined;
            else client = undefined;
            const peer = isAdapter ? client : adapter;
            if (peer) peer.terminate();
        });
    }

    function listener(tunnel) {
        const http = createServer((_, res) => res.writeHead(404).end());
        http.on('upgrade', (req, socket, head) => {
            const isAdapter = req.url === (tunnel ? path : '/adapter');
            if (!isAdapter && (tunnel || req.url !== '/ws')) {
                socket.end('HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n');
            } else if (client || (isAdapter ? adapter : adapter?.readyState !== WebSocket.OPEN)) {
                socket.end('HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\n\r\n');
            } else {
                sockets.handleUpgrade(req, socket, head, ws => attach(ws, isAdapter));
            }
        });
        return http;
    }
    const lan = listener(false);
    const ingress = listener(true);
    const heartbeat = setInterval(() => {
        for (const ws of sockets.clients) {
            if (!ws.alive) ws.terminate();
            else {
                ws.alive = false;
                ws.ping();
            }
        }
    }, 15000);
    function close() {
        clearInterval(heartbeat);
        for (const ws of sockets.clients) ws.terminate();
        sockets.close();
        lan.close();
        ingress.close();
    }
    try {
        await once(lan.listen(port, host), 'listening');
        await once(ingress.listen(tunnelPort, tunnelHost), 'listening');
        return { port: lan.address().port, tunnelPort: ingress.address().port, path, close };
    } catch (error) {
        close();
        throw error;
    }
}

async function main() {
    const quick = process.argv.includes('--tunnel');
    const tunnelHost = quick ? '127.0.0.1' : process.env.REMOTE_INGRESS_HOST || '127.0.0.1';
    const tunnelPort = quick ? 35002 : Number(process.env.REMOTE_INGRESS_PORT || 35002);
    const service = await bridge({ log: console.log, path: process.env.REMOTE_PATH,
        tunnelHost, tunnelPort });
    console.log('Local client: ws://127.0.0.1:' + service.port + '/ws');
    for (const nic of Object.values(networkInterfaces()).flat()) {
        if (nic.family !== 'IPv4' || nic.internal) continue;
        const base = 'ws://' + nic.address + ':' + service.port;
        console.log('LAN client: ' + base + '/ws   Remote (LAN): ' + base + '/adapter');
    }
    console.log('Anyone who can reach the LAN port can send CAN commands. One client at a time.');
    const origin = 'http://' + tunnelHost + ':' + service.tunnelPort;
    if (!quick) {
        console.log('For a named tunnel, route to ' + origin + ' and use path ' + service.path);
        return;
    }
    const tunnel = spawn('cloudflared', ['tunnel', '--no-autoupdate', '--url', origin],
        { stdio: ['ignore', 'ignore', 'pipe'] });
    createInterface({ input: tunnel.stderr }).on('line', line => {
        const url = line.match(/https:\/\/[-a-z0-9]+\.trycloudflare\.com/);
        if (url) console.log('Settings → Remote: ' + url[0].replace('https:', 'wss:') + service.path);
        else if (line.includes('ERR')) console.error(line);
    });
    tunnel.on('error', error => console.error(error.message));
    tunnel.on('close', code => {
        service.close();
        process.exitCode = code ?? 1;
    });
    for (const signal of ['SIGINT', 'SIGTERM']) {
        process.once(signal, () => { service.close(); tunnel.kill(); });
    }
}

module.exports = { bridge };
if (require.main === module) main().catch(error => {
    console.error(error.message);
    process.exitCode = 1;
});
