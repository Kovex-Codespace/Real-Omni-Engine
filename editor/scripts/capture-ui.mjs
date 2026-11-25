import { chromium } from 'playwright';
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { extname, resolve, sep } from 'node:path';

const root=resolve('editor/dist');
const types={'.html':'text/html','.css':'text/css','.js':'text/javascript','.json':'application/json'};
const server=createServer(async(req,res)=>{
 try{const pathname=decodeURIComponent(new URL(req.url,'http://localhost').pathname);const target=resolve(root,'.'+pathname);if(!target.startsWith(root+sep)&&target!==root)throw new Error('Invalid path');const data=await readFile(target);res.writeHead(200,{'content-type':types[extname(target)]||'application/octet-stream'});res.end(data)}
 catch{res.writeHead(404);res.end('Not found')}
});
await new Promise(ok=>server.listen(4173,'127.0.0.1',ok));
let browser;
try{
 browser=await chromium.launch({headless:true,args:['--no-sandbox']});
 const page=await browser.newPage({viewport:{width:1600,height:1000},deviceScaleFactor:1});
 page.on('pageerror',e=>{throw e});
 await page.goto('http://127.0.0.1:4173/index.html',{waitUntil:'domcontentloaded'});
 await page.locator('#project-list .project-empty').waitFor();
 await page.waitForTimeout(250);
 await page.screenshot({path:'artifacts/editor-ui/home-project-manager.png',fullPage:true});
 await page.locator('#new-project').click();
 await page.locator('#project-modal:not(.hidden)').waitFor();
 await page.screenshot({path:'artifacts/editor-ui/new-project-dialog.png',fullPage:true});
 await page.locator('#close-modal').click();
 await page.goto('http://127.0.0.1:4173/editor.html?project=Screenshot%20Demo&template=3d',{waitUntil:'domcontentloaded'});
 await page.waitForSelector('#view canvas',{timeout:30000});
 await page.waitForTimeout(800);
 await page.screenshot({path:'artifacts/editor-ui/editor-workspace.png',fullPage:true});
 await page.locator('[data-right-tab="assistant"]').click();
 await page.locator('#assistant-panel:not(.hidden)').waitFor();
 await page.locator('#chat-input').fill('hello');
 await page.locator('#chat-send').click();
 await page.getByText('You typed: hello').waitFor({timeout:5000});
 await page.screenshot({path:'artifacts/editor-ui/ai-placeholder.png',fullPage:true});
 console.log('Captured Home, New Project dialog, Editor and AI placeholder PNGs.');
}finally{if(browser)await browser.close();await new Promise(ok=>server.close(ok))}
