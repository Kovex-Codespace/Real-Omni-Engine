import { chromium } from 'playwright';
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { extname, resolve, sep } from 'node:path';

const root = resolve('editor');
const types = { '.html':'text/html', '.css':'text/css', '.js':'text/javascript', '.json':'application/json' };
const server = createServer(async (req,res) => {
  try {
    const pathname = decodeURIComponent(new URL(req.url,'http://localhost').pathname);
    const target = resolve(root, '.' + pathname);
    if (!target.startsWith(root + sep) && target !== root) throw new Error('Invalid path');
    const data = await readFile(target);
    res.writeHead(200, {'content-type':types[extname(target)] || 'application/octet-stream'});
    res.end(data);
  } catch { res.writeHead(404); res.end('Not found'); }
});
await new Promise(resolveListen => server.listen(4173,'127.0.0.1',resolveListen));
let browser;
try {
  browser = await chromium.launch({headless:true,args:['--no-sandbox']});
  const page = await browser.newPage({viewport:{width:1600,height:1000},deviceScaleFactor:1});
  page.on('pageerror',error=>{throw error;});
  await page.goto('http://127.0.0.1:4173/index.html',{waitUntil:'domcontentloaded'});
  await page.waitForSelector('#view canvas',{timeout:30000});
  await page.waitForFunction(()=>document.querySelector('#status')?.textContent.includes('Ready'),{timeout:30000});
  await page.waitForTimeout(1200);
  await page.screenshot({path:'artifacts/editor-ui/editor-workspace.png',fullPage:true});
  await page.locator('[data-right-tab="assistant"]').click({timeout:10000});
  await page.locator('#assistant-panel:not(.hidden)').waitFor({timeout:5000});
  await page.locator('#chat-input').fill('hello');
  await page.locator('#chat-send').click();
  await page.getByText('You typed: hello').waitFor({timeout:5000});
  await page.screenshot({path:'artifacts/editor-ui/ai-placeholder.png',fullPage:true});
  await page.setViewportSize({width:1280,height:820});
  await page.waitForTimeout(300);
  await page.screenshot({path:'artifacts/editor-ui/editor-compact.png',fullPage:true});
  console.log('Captured editor-workspace.png, ai-placeholder.png, editor-compact.png');
} finally {
  if (browser) await browser.close();
  await new Promise(resolveClose=>server.close(resolveClose));
}