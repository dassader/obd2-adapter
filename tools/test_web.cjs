const { execFileSync } = require('node:child_process');
const { gunzipSync } = require('node:zlib');
const { chromium } = require('playwright');
const { WebSocketServer } = require('ws');
const http = require('node:http');
const { readFileSync } = require('node:fs');
const assert = require('node:assert/strict');
(async () => {
    const bundle = process.env.SETTINGS_BUNDLE;
    const settings = bundle ? readFileSync(bundle) : `
        const gear = document.createElement('button');
        gear.textContent = 'Settings';
        document.getElementById('root').replaceChildren(gear);`;
    let loadingTest, installedScript;
    const host = http.createServer(async (req, res) => {
        if (req.url === '/v1/app.js?x=1&v=4' && installedScript) {
            return res.writeHead(200, { 'content-type': 'text/javascript' }).end(installedScript);
        }
        if (req.url.split('?')[0] !== '/adapter-ui/settings.js') return res.writeHead(404).end();
        if (loadingTest && !(await loadingTest())) return res.writeHead(503).end();
        res.writeHead(200, { 'content-type': 'text/javascript;charset=utf-8' }).end(settings);
    });
    await new Promise(resolve => host.listen(0, '127.0.0.1', resolve));
    const appPack = 'build/ws-qa/app.html.pack';
    execFileSync('bash', ['tools/pack_web.sh', 'components/host_link/index.html', appPack,
        'http://127.0.0.1:' + host.address().port + '/adapter-ui/']);
    let home = readFileSync(appPack);
    const html = gunzipSync(home).toString();
    assert.ok(!/appData|appList|WebSocket/.test(html));
    const render = (input, path) =>
        execFileSync('build/ws-qa/test_launcher', [path], { input });
    const full = 'X\thttps://example.com/'.padEnd(2000, 'a');
    const path = '/apps/6e8bff5ed0a440f2';
    assert.ok(render(full, path).toString().includes(full + '</script>'));
    assert.equal(render(full, '/').length, 0);
    assert.equal(render('!', path).length, 0);
    const first = 'Scan\thttps://example.com/a', second = 'Logs\thttps://example.com/b';
    const bookmark = '/apps/046a4934057f51cf';
    const renamed = first.replace('Scan', 'Check') + '\th';
    const one = render(second + '\n' + renamed, bookmark).toString();
    assert.ok(one.includes(renamed + '</script>') && !one.includes(second));
    assert.equal(render(second, bookmark).length, 0);
    assert.equal(render(first + '\n' + renamed, bookmark).length, 0);
    for (const missing of ['/apps/', '/apps/settings/', '/apps/nope', bookmark + '/a', '/apps/%2e%2e']) {
        assert.equal(render(first, missing).length, 0);
    }
    assert.equal(render('', '/apps/settings').length, 0);
    let apps = '', rejectApps = false, failRead = false;
    const requests = [];
    let exclusive = false, reserved = false, claims = 0;
    const server = http.createServer((req, res) => {
        requests.push(req.url);
        const route = req.url.split('?')[0];
        if (route === '/disconnect') {
            if (req.method !== 'POST') return res.writeHead(405).end();
            assert.equal(req.headers['content-length'], '0');
            assert.equal(req.headers['sec-fetch-dest'], 'document');
            assert.equal(req.headers['sec-fetch-mode'], 'navigate');
            reserved = true;
            for (const socket of wss.clients) socket.close(4001);
            return res.writeHead(303, {
                location: '/', 'cache-control': 'no-store',
                'set-cookie': 'obd_claim=12345; Max-Age=10; Path=/; SameSite=Lax',
            }).end();
        }
        const body = route === '/' ? home : render(failRead ? '!' : apps, route);
        if (!body.length) return res.writeHead(404).end();
        if (route === '/') res.setHeader('content-encoding', 'gzip');
        res.writeHead(200, {
            'content-type': 'text/html;charset=utf-8', 'cache-control': 'no-store',
        }).end(body);
    });
    const wss = new WebSocketServer({
        server, path: '/ws',
        verifyClient({ req }, allow) {
            if (reserved && req.url === '/ws?claim=12345') {
                reserved = false;
                claims++;
                return allow(true);
            }
            allow(!exclusive || (!reserved && !wss.clients.size), 503, 'Adapter busy');
        },
    });
    const errors = [], commands = [], origins = [];
    let connected = 0;
    wss.on('connection', (ws, request) => {
        origins.push(request.headers.origin);
        ++connected;
        ws.on('message', (message, binary) => {
            assert.equal(binary, false);
            assert.equal(message.at(-1), 13);
            const cmd = message.toString().trim();
            commands.push(cmd);
            if (cmd === 'AT+APPS?') {
                if (failRead) return ws.send('ERROR\r\r>');
                return ws.send('+APPS:' + Buffer.from(apps).toString('hex').toUpperCase() + '\r\r>');
            }
            if (cmd === 'AT+REMOTE?') return ws.send('+REMOTE:OFF\rOK\r\r>');
            if (cmd.startsWith('AT+APPS=')) {
                if (rejectApps) return ws.send('ERROR\r\r>');
                assert.match(cmd, /^AT\+APPS=(?:[a-f0-9]{2}){0,2000}$/i);
                apps = Buffer.from(cmd.slice(8), 'hex').toString();
            } else {
                assert.equal(cmd, 'ATI');
                ws.send('ESP32\r');
            }
            ws.send('OK\r\r>');
        });
    });
    await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
    const browser = await chromium.launch({ channel: 'chrome', headless: true });
    try {
        const context = await browser.newContext({ viewport: { width: 900, height: 810 }, hasTouch: true });
        const shell = await context.newPage();
        // Simulate accepting Chrome's local network prompt for this test context.
        await shell.context().grantPermissions(['local-network-access']);
        shell.setDefaultTimeout(6000);
        shell.on('pageerror', (e) => errors.push(e.message));
        const root = 'http://127.0.0.1:' + server.address().port + '/';
        const demoMarkup = '<a target="_top">Back</a><h1>Test application</h1><pre></pre>';
        const demoScript = `
            document.querySelector('a').href = new URL('/', window.name).href;
            const ws = new WebSocket('ws://' + new URL(window.name).host + '/ws');
            ws.onopen = () => ws.send('ATI\\r');
            ws.onmessage = event => document.querySelector('pre').textContent += event.data;
        `;
        const demo = demoMarkup + '<script>' + demoScript + '</script>';
        await shell.route('https://diag.example.com/**', route =>
            route.fulfill({ contentType: 'text/html;charset=utf-8', body: demo }));
        const frame = shell.frameLocator('iframe');
        const settingsButton = frame.getByRole('button', { name: 'Settings', exact: true });
        async function leaveApp(internal = false) {
            assert.equal(wss.clients.size, 1);
            const current = [...wss.clients][0];
            const closed = internal ? null : new Promise(resolve => current.once('close', resolve));
            await frame.getByRole(internal ? 'button' : 'link', {name:'Back', exact:true}).click();
            await settingsButton.waitFor();
            if (bundle) await frame.locator('.add-app').waitFor();
            if (internal) {
                assert.equal([...wss.clients][0], current);
                assert.equal(wss.clients.size, 1);
                return;
            }
            await Promise.race([closed, new Promise((_, reject) =>
                setTimeout(() => reject(Error('Socket still open')), 3000).unref())]);
            assert.equal(shell.url(), root);
            assert.equal(wss.clients.size, bundle ? 1 : 0);
        }
        await shell.goto(root);
        await settingsButton.waitFor();
        assert.equal(await shell.title(), 'Apps');
        assert.equal(await shell.locator('main,header,button').count(), 0);
        if (bundle) {
            await frame.locator('.add-app').waitFor();
            assert.deepEqual(commands, ['AT+APPS?']);
        }
        assert.equal(connected, bundle ? 1 : 0);
        assert.deepEqual(requests, ['/']);
        // Hold the only remote resource. The local frame must already be usable.
        const slow = await browser.newPage({viewport:{width:320,height:568},reducedMotion:'reduce'});
        await slow.context().grantPermissions(['local-network-access']);
        slow.setDefaultTimeout(5000);
        let resume;
        const held = new Promise(resolve => { resume = resolve; });
        let attempts = 0;
        loadingTest = async () => {
            if (++attempts === 1) await held;
            return attempts !== 2;
        };
        await slow.goto(root, {waitUntil:'domcontentloaded'});
        const inside = slow.frameLocator('iframe');
        const status = inside.locator('#msg');
        const retry = inside.getByRole('button',{name:'Retry'});
        const background = el => getComputedStyle(el).backgroundColor;
        assert.equal(await slow.locator('html').evaluate(background), 'rgb(16, 18, 20)');
        assert.equal(await inside.locator('html').evaluate(background), 'rgb(16, 18, 20)');
        assert.equal(await status.innerText(), 'Loading apps…');
        assert.equal(await retry.isVisible(), false);
        assert.equal(await inside.locator('#boot').evaluate(el => el.getAnimations({subtree:true}).length), 0);
        const tile = inside.locator('#boot svg');
        const pos = await tile.boundingBox();
        await retry.waitFor({timeout:14000});
        assert.deepEqual(await tile.boundingBox(), pos);
        assert.equal(await status.innerText(), 'Still loading…');
        resume();
        const ready = inside.getByRole('button',{name:'Settings',exact:true});
        await ready.waitFor({timeout:4000});
        assert.equal(await inside.locator('#boot').count(), 0);
        await slow.reload({waitUntil:'domcontentloaded'});
        await retry.waitFor({timeout:3000});
        assert.match(await status.innerText(), /Could not load/);
        const beforeRetry = requests.length;
        await retry.click();
        await ready.waitFor({timeout:4000});
        assert.equal(requests.length, beforeRetry);
        assert.equal(attempts, 3);
        if (bundle) await inside.locator('.add-app').waitFor();
        loadingTest = undefined;
        await slow.close();
        const diagURL = 'https://diag.example.com/Case?a=1,b=2#Main';
        const name = 'Диагностика "</script><script>throw 1</script> & \\';
        const link = '/apps/5286ea4b7cf97ad0';
        if (bundle) {
            failRead = true;
            await shell.reload();
            await frame.getByRole('alert').waitFor();
            assert.equal(await frame.getByText('Add app').count(), 0);
            failRead = false;
            await shell.reload();
            const modal = frame.getByRole('dialog');
            const add = modal.getByRole('button', {name:'Add app'});
            await frame.getByRole('button', {name:'Add app'}).tap();
            await modal.getByLabel('Name',{exact:true}).fill(name);
            for (const invalid of ['javascript:alert(1)', root, 'https://user:secret@example.com', 'https://example.com/' + 'x'.repeat(2000)]) {
                await modal.getByLabel('App URL').fill(invalid);
                await add.click();
                await modal.getByRole('alert').waitFor();
            }
            assert.ok(!commands.some(c => c.startsWith('AT+APPS=')));
            await modal.getByLabel('App URL').fill(diagURL);
            await modal.getByRole('radio',{name:'Diagnostics'}).check();
            rejectApps = true;
            await add.click();
            await modal.getByText(/adapter rejected/).waitFor();
            assert.equal(apps, '');
            rejectApps = false;
            await add.click();
            await modal.waitFor({state:'detached'});
            assert.equal(apps, name+'\t'+diagURL+'\t1');
        } else {
            apps = name+'\t'+diagURL+'\t1';
        }
        await shell.reload();
        await settingsButton.waitFor();
        assert.equal(await frame.locator('#appList').count(), 0);
        if (bundle) await frame.locator('.add-app').waitFor();
        assert.equal(wss.clients.size, bundle ? 1 : 0);
        if (bundle) {
            const row = frame.locator('.app-card a');
            assert.equal(await row.getAttribute('href'), new URL(link,root).href);
            assert.equal(await row.locator('strong').textContent(), name);
            await row.click();
        } else {
            await shell.goto(new URL(link, root).href);
        }
        await frame.getByText(/ESP32/).waitFor();
        assert.equal(await shell.getAttribute('iframe', 'src'), diagURL);
        assert.equal(await shell.title(), name);
        for (const width of [320, 390, 900]) {
            await shell.setViewportSize({ width, height: 810 });
            assert.deepEqual(await shell.locator('iframe').boundingBox(), {x:0,y:0,width,height:810});
        }
        assert.equal(origins.at(-1),'https://diag.example.com');
        assert.equal(wss.clients.size, 1);
        await leaveApp();
        if (bundle) {
            const modal = frame.getByRole('dialog');
            await frame.getByRole('button',{name:/Edit Диагностика/}).click();
            await modal.getByLabel('Name',{exact:true}).fill('Updated');
            await modal.getByRole('radio',{name:'Key'}).check();
            await modal.getByText('Save changes').click();
            await frame.getByText('Updated',{exact:true}).waitFor();
            assert.equal(apps,'Updated\t'+diagURL+'\ta');
            assert.equal((await shell.request.get(new URL(link,root).href)).status(),200);
            await frame.getByRole('button',{name:'Edit Updated'}).click();
            const remove = modal.getByRole('button',{name:'Delete app',exact:true});
            await remove.click();
            await modal.getByText('Cancel').click();
            await remove.click();
            await remove.click();
            await frame.getByText('No apps yet').waitFor();
            assert.equal(apps,'');
        } else {
            apps = '';
        }
        assert.equal((await shell.request.get(new URL(link,root).href)).status(),404);
        assert.equal(wss.clients.size, bundle ? 1 : 0);
        // The UI project exercises individual settings screens. Here we verify
        // that navigating to Settings stays inside the same frame and session.
        if (bundle) {
            const count = requests.length;
            const socket = [...wss.clients][0];
            await settingsButton.tap();
            await frame.locator('#menu').waitFor();
            await frame.getByRole('button', {name: 'LED', exact: true}).waitFor();
            assert.equal(shell.url(), root);
            assert.equal([...wss.clients][0], socket);
            assert.equal(origins.at(-1), 'null');
            await leaveApp(true);
            assert.equal(requests.length, count);
        }
        assert.ok(requests.every(url => ['/', link].includes(url)));
        const scriptBase = 'http://127.0.0.1:' + host.address().port + '/v1/';
        const scriptURL = scriptBase + 'app.js?x=1&v=4';
        let hash = 14695981039346656037n;
        for (const byte of Buffer.from(scriptURL)) {
            hash = BigInt.asUintN(64, (hash ^ BigInt(byte)) * 1099511628211n);
        }
        apps = 'Script app\t' + scriptURL;
        installedScript = 'document.getElementById("root").innerHTML=' + JSON.stringify(demoMarkup) + ';' + demoScript;
        await shell.goto(new URL('/apps/' + hash.toString(16).padStart(16, '0'), root).href);
        await frame.getByText(/ESP32/).waitFor();
        assert.equal(await shell.getAttribute('iframe', 'src'), null);
        assert.equal(await frame.locator('#root').evaluate(el => el.baseURI), scriptBase);
        assert.equal(origins.at(-1), 'null');
        await leaveApp();
        if (bundle) {
            exclusive = true;
            const other = await shell.context().newPage();
            const secondFrame = other.frameLocator('iframe');
            other.setDefaultTimeout(8000);
            await other.setViewportSize({width: 360, height: 700});
            await other.goto(root);
            const disconnect = secondFrame.getByRole('button', {name: 'Disconnect all clients'});
            await disconnect.waitFor();
            assert.equal(await secondFrame.locator('a[href*="disconnect"], form[action*="disconnect"]').count(), 0);
            await disconnect.tap();
            await secondFrame.getByRole('button', {name:'Cancel'}).tap();
            assert.ok(!requests.includes('/disconnect'));
            assert.equal(wss.clients.size, 1);
            await disconnect.tap();
            await secondFrame.getByRole('button', {name:'Continue'}).tap();
            await secondFrame.locator('.add-app').waitFor();
            await frame.getByText(/Disconnected by another session/).waitFor();
            assert.equal(other.url(), root);
            assert.equal(claims, 1);
            assert.equal(requests.filter(path => path === '/disconnect').length, 1);
            assert.equal(wss.clients.size, 1);
            assert.equal(await other.evaluate(() => document.cookie.includes('obd_claim=')), false);
            await other.close();
            await shell.waitForTimeout(2800);
            assert.equal(wss.clients.size, 0);

            execFileSync('bash', ['tools/pack_web.sh', 'components/host_link/index.html', appPack,
                'https://offline.invalid/', bundle]);
            home = readFileSync(appPack);
            await shell.route('https://**/*', route => route.abort());
            await shell.goto(root);
            await frame.locator('.add-app').waitFor();
            await frame.getByRole('button', {name: 'Settings', exact: true}).tap();
            await frame.getByRole('button', {name: 'Remote', exact: true}).tap();
            const field = frame.getByLabel('WebSocket URL');
            assert.equal(await field.inputValue(), '');
            assert.ok(await frame.getByRole('button', {name: 'Enable Remote'}).isDisabled());
            await field.fill('ws://other.example/adapter');
            assert.equal(await field.inputValue(), 'ws://other.example/adapter');
            assert.equal(commands.at(-1), 'AT+REMOTE?');
            console.log('OK: offline bundle starts with Remote disabled and no preset URL');
        }
        assert.deepEqual(errors, []);
        console.log('OK: launcher, loading, retries, app routes and socket handoff');
        if (bundle) console.log('OK: shared Apps and Settings session, app edits and recovery');
    } finally {
        await browser?.close();
        wss.close();
        server.close();
        host.close();
    }
})().catch((e) => {
    console.error(e);
    process.exit(1);
});
