import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, writeFile, rm, readFile, mkdir, symlink } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawnSync } from 'node:child_process';

const cli = fileURLToPath(new URL('../tools/famemu-cli/famemu.mjs', import.meta.url));
test('offline creator loop binds reviewed listing and cartridge to one explicit upload', async t => {
  const dir = await mkdtemp(join(tmpdir(), 'famemu-cli-'));
  t.after(() => rm(dir, { recursive: true, force: true }));
  const mock = join(dir, 'mock.mjs');
  await writeFile(mock, `
    import assert from 'node:assert/strict';
    globalThis.fetch = async (url, opts) => {
      assert.equal(process.env.FIXTURE_UPLOAD, 'yes', 'local operation attempted a network request');
      assert.equal(url, 'https://play.famemu.aulenor.com/api/publish');
      assert.equal(opts.method, 'POST');
      assert.equal(opts.redirect, 'error');
      assert.equal(opts.headers.Authorization, 'Bearer fixture');
      assert.equal(JSON.parse(opts.body).title,'Preview');
      return Response.json({game:{slug:'preview'}},{status:201});
    };
  `);
  const run = (args, status = 0, upload = false) => {
    const result = spawnSync(process.execPath, ['--import',mock,cli,...args], {
      cwd: dir, encoding:'utf8', timeout:15000,
      env:{ HOME:dir, FAMEMU_API_KEY:upload?'fixture':'', FIXTURE_UPLOAD:upload?'yes':'no' },
    });
    assert.equal(result.status,status,result.stdout + result.stderr);
    if (args.includes('--json')) return JSON.parse(result.stdout);
  };
  run(['init','preview','--template','minimal']);
  run(['init','preview'],1);
  run(['check','preview','--frames','0','--json'],1);
  run(['check','preview','--frames','-8','--json'],1);
  assert.equal(run(['check','preview','--json']).framesSimulated,120);
  const plan = () => run(['plan','preview','--json']);
  const first = plan();
  assert.equal(first.published,false);
  assert.equal(first.check.cartridgeSha256,first.cartridgeSha256);
  assert.equal(plan().digest,first.digest);
  assert.equal(first.files.length,2);
  run(['publish','preview','--json'],1);
  const upload = ['publish','preview','--json','--approve',first.digest];
  run(upload,1);
  run([...upload,'--store','https://other.example'],1,true);
  run([...upload,'--title','Something else'],1,true);
  assert.deepEqual(run(upload,0,true),{published:true,digest:first.digest,slug:'preview'});
  const hidden = join(dir,'preview/.draft.wick');
  await writeFile(hidden, '// unpublished draft');
  assert.equal(plan().digest, first.digest);
  run(['init','duplicates','--template','minimal']);
  await mkdir(join(dir,'duplicates/assets/a'),{recursive:true});
  await mkdir(join(dir,'duplicates/assets/b'),{recursive:true});
  for (const folder of ['a','b']) await writeFile(join(dir,'duplicates/assets', folder,'same.txt'),folder);
  assert.match(run(['plan','duplicates','--json'],1).error, /Ambiguous packaged filename/);
  if (process.platform !== 'win32') {
    run(['init','linked','--template','minimal']);
    await symlink(hidden, join(dir,'linked/alias.wick'));
    assert.match(run(['plan','linked','--json'],1).error, /linked entries/);
  }
  const src = join(dir,'preview/main.wick');
  await writeFile(src,(await readFile(src,'utf8')) + '\n// revised');
  assert.notEqual(plan().digest,first.digest);
  run(upload,1,true);
});
