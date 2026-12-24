// Run after make release. Only uses an isolated state directory and loopback ports.
import assert from 'node:assert/strict';
import {mkdtemp, readFile, writeFile, symlink, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {spawn} from 'node:child_process';
import {createServer} from 'node:net';
import {once} from 'node:events';
import {setTimeout as sleep} from 'node:timers/promises';
import {api, templates} from '../extension/api.js';

async function port() {
  const server = createServer().listen(0, '127.0.0.1');
  await once(server, 'listening');
  const number = server.address().port;
  server.close();
  return number;
}
const state = await mkdtemp(join(tmpdir(), 'mcp-templates-'));
const file = join(state, 'config.json');
const [pub, local] = await Promise.all([port(), port()]);
const base = 'http://127.0.0.1:' + local;
const root = join(state, '模板 库');
const token = 'test-only';
globalThis.chrome = {storage: {local: {get: async () => ({connection: {base, token}})}}};
await writeFile(file, JSON.stringify({
  stateDb: join(state, 'test.db'), listenHost: '127.0.0.1', listenPort: pub,
  publicOrigin: 'http://127.0.0.1:' + pub, localBearerToken: token,
  oauthOwnerCode: 'test', oauthSigningSecret: 'test',
  localListener: {enabled:true, listenHost:'127.0.0.1', listenPort:local, authMode:'static_token'},
}));
const child = spawn('./bin/mcpd', ['serve','--config',file], {stdio:'inherit'});
try {
  for (let i=0; i<80; i++) {
    if (await fetch(base + '/healthz').catch(() => false)) break;
    await sleep(50);
  }
  assert.equal((await fetch(base + '/api/template-root')).status, 401);
  assert.equal((await fetch(base + '/api/template-root',{headers:{Origin:'https://chatgpt.com'}})).status,403);
  assert.equal((await fetch('http://127.0.0.1:'+pub+'/api/template-root')).status,404);
  const def = (await api('template-root')).root;
  assert.ok(def.endsWith('/templates'));
  await api('templates/old', {content:'legacy'});
  await assert.rejects(api('template-root',{root:'relative'}));
  await assert.rejects(api('template-root',{root:state}));
  assert.equal((await api('template-root',{root})).root,root);
  assert.equal((await api('template-root')).root, root);
  await templates({category:'写作',name:'润色',content:'# 中文\n{{input}}'});
  assert.equal(await readFile(join(root,'写作','润色.md'),'utf8'),'# 中文\n{{input}}');
  const items = await templates({category:'翻译',name:'润色',content:'translate'});
  assert.equal(items.length,2);
  assert.equal(items.find(t=>t.category==='翻译').content,'translate');
  await symlink(state, join(root,'link'));
  await assert.rejects(api('templates/link/test',{content:'blocked'}));
  await assert.rejects(api('templates/a%2Fb/test',{content:'blocked'}));
  await api('template-root',{root:''});
  assert.equal((await templates())[0].content,'legacy');
  await api('template-root',{root});
  assert.equal((await templates()).length,2);
  console.log('template integration passed');
} finally {
  if (child.exitCode === null) {
    child.kill('SIGTERM');
    const timer = setTimeout(()=>child.kill('SIGKILL'),2000);
    await once(child,'exit');
    clearTimeout(timer);
  }
  await rm(state,{recursive:true,force:true});
}
