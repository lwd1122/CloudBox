
const {chromium} = require('playwright'), cp = require('child_process'), path = require('path'),
      fs = require('fs'), assert = require('node:assert/strict');
const base = path.resolve(__dirname, '..'),
      temp = fs.mkdtempSync(path.join(process.cwd(), 'cloudbox-'));
const port = 18000 + Math.floor(Math.random() * 25000), origin = 'http://127.0.0.1:' + port;
const server = cp.spawn(
    path.resolve(process.argv[2] || 'build/cloudbox.exe'), ['--port', String(port)],
    {cwd: temp, windowsHide: true});
let browser, p;
(async () => {
  try {
    browser = await chromium.launch({
      executablePath:
          process.env.CHROME_PATH || 'C:/Program Files/Google/Chrome/Application/chrome.exe',
      headless: true,
      downloadsPath: temp
    });
    p = await browser.newPage({acceptDownloads: true, viewport: {width: 1360, height: 844}});
    p.setDefaultTimeout(7500);
    const errors = [];
    p.on('pageerror', e => {
      console.error(e);
      errors.push(e)
    });
    const click = a => p.click(`[data-act="${a}"]`), form = () => p.click('dialog .foot .primary'),
          show = s => p.waitForSelector(s);
    await p.goto(origin);
    await show('#auth');
    await p.screenshot({path: path.join(base, 'docs/login.png')});
    await click('switch');
    await p.fill('[name=username]', 'CloudUser');
    await p.fill('[name=password]', 'Demo-2026-local');
    await p.click('#auth .primary');
    await click('seed');
    await show('button[title="远山日落.png"]');
    await click('favorite:5');
    await show('.gold');
    await p.waitForTimeout(3800);
    await p.screenshot({path: path.join(base, 'docs/dashboard.png')});
    await click('preview:5');
    await show('img.preview');
    await click('close');
    await click('share:5');
    await form();
    await show('#url');
    let link = await p.inputValue('#url');
    assert.equal((await fetch(link)).status, 200);
    await form();
    await p.waitForSelector('dialog', {state: 'hidden'});
    assert.equal((await fetch(link)).status, 404);
    await click('more:3');
    await click('rename:3');
    await p.fill('dialog input', '文档.md');
    await form();
    await show('[title="文档.md"]');
    await click('more:3');
    await click('move:3');
    await p.selectOption('dialog select', '1');
    await form();
    await p.waitForSelector('[title="文档.md"]', {state: 'hidden'});
    await click('open:1');
    await show('[title="文档.md"]');
    await click('nav:all');
    const buffer = Buffer.alloc(3 * 1024 * 1024 + 237, 87),
          upload = buf => p.setInputFiles(
              '#pick', {name: '测试.txt', mimeType: 'application/octet-stream', buffer: buf});
    await p.route('**/api/chunk?*', async route => {
      await new Promise(r => setTimeout(r, 250));
      await route.continue()
    });
    const first = p.waitForResponse(r => r.url().includes('/api/chunk?'));
    await upload(buffer);
    await first;
    await click('pause');
    await show('[data-act="resume:6"]');
    await p.reload();
    await click('nav:tasks');
    await show('[data-act="resume:6"]');
    let info = await p.evaluate(() => fetch('/api/status?id=6').then(r => r.json()));
    assert(info.received > 0 && info.received < buffer.length);
    await click('resume:6');
    await upload(Buffer.alloc(buffer.length, 80));
    await show('dialog pre');
    assert.match(await p.innerText('dialog pre'), /内容不符/);
    await click('close');
    await click('resume:6');
    await upload(buffer);
    await show('[data-act="get:6"]');
    await p.unrouteAll({behavior: 'wait'});
    const dl = p.waitForEvent('download');
    await click('get:6');
    const saved = await dl;
    assert.equal(saved.suggestedFilename(), '测试.txt');
    assert(buffer.equals(fs.readFileSync(await saved.path())));
    await saved.delete();
    await click('more:6');
    await click('trash:6');
    await form();
    await p.waitForSelector('dialog', {state: 'hidden'});
    await click('nav:bin');
    await click('restore:6');
    await show('.empty');
    await click('nav:all');
    await show('[data-act="get:6"]');
    await p.setViewportSize({width: 390, height: 844});
    assert(await p.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
    await click('logout');
    await show('#auth');
    assert.equal(errors.length, 0);
    console.log('Browser OK, resumed at', info.received);
  } catch (e) {
    if (p) console.error((await p.locator('body').innerText()).slice(-500));
    console.error(e);
    process.exitCode = 1
  } finally {
    server.kill();
    if (browser) await browser.close();
    for (const f of ['cloudbox.db', 'cloudbox.db-wal', 'cloudbox.db-shm']) {
      const file = path.join(temp, f);
      if (fs.existsSync(file)) fs.unlinkSync(file)
    }
    fs.rmdirSync(temp)
  }
})();
