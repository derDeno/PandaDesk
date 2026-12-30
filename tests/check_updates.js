// Run with node tests/check_updates.js; exercise the web UI's actual update checker.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const html = fs.readFileSync(path.join(__dirname, '../web/index.html'), 'utf8');
const script = require('./shared_web').pageScript(html);
const releaseNotesScript = require('./shared_web').shared('release-notes.js');
const otaScript = require('./shared_web').shared('ota.js');
const api = 'https://api.github.com/repos/derDeno/PandaDesk/releases/latest';
const deviceApi = '/api/v1/update/github';
const releaseUrl = 'https://github.com/derDeno/PandaDesk/releases/tag/v2.1.0';
const asset = (kind, version) => ({name: `pandadesk-v${version}-${kind}.bin`, state: 'uploaded', size: 1024});
const release = {tag_name: 'v2.1.0', draft: false, prerelease: false,
  html_url: 'javascript:alert(1)', assets: [asset('full', '2.1.0'), asset('ota', '2.1.0')]};

function page(payload = release, deviceRelease = null) {
  const elements = new Map([...html.matchAll(/id="([^"]+)"/g)].map(([, id]) => [`#${id}`, {
    hidden: true, textContent: '', setAttribute(name, value) { this[name] = value; },
    removeAttribute(name) { delete this[name]; },
    showModal() { this.open = true; }, close() { this.open = false; }
  }]));
  const element = selector => {
    assert(elements.has(selector), `Missing ${selector}`);
    return elements.get(selector);
  };
  const timers = new Map();
  let timerId = 0;
  const requests = [];
  const context = vm.createContext({
    AbortController, AbortSignal, document: {querySelector: element, querySelectorAll: () => []},
    location: {hostname: 'pandadesk.local'},
    setTimeout(callback, delay) { timers.set(++timerId, {callback, delay}); return timerId; },
    clearTimeout(id) { timers.delete(id); },
    fetch: async (url, options) => {
      requests.push({url, options});
      if (url === deviceApi && !deviceRelease) return {ok: false, status: 404};
      return {ok: true, json: async () => url === deviceApi ? deviceRelease : payload};
    }
  });
  vm.runInContext(releaseNotesScript, context);
  vm.runInContext(script.slice(0, script.lastIndexOf('    bindMovementControls();')), context);
  const run = code => vm.runInContext(code, context);
  const state = (firmware = '2.0.0') => {
    context.state = {firmware_version: firmware};
    run('showDeviceStatus(state)');
  };
  return {context, run, state, element, timers, requests};
}

// Exercise the registry card with a minimal shadow DOM, separate from device.js's fallback controls.
function mountCard(view) {
  const {context, element, run} = view;
  const nodes = new Map();
  const root = {
    set innerHTML(markup) {
      for (const [, id] of markup.matchAll(/id="([^"]+)"/g)) {
        nodes.set(id, {classList: {toggle() {}}, showModal() { this.open = true; }, close() { this.open = false; }});
      }
    },
    getElementById: id => nodes.get(id),
    querySelector: () => ({}), querySelectorAll: () => [], append() {}
  };
  const host = element('#ota-card');
  host.attachShadow = () => host.shadowRoot = root;
  for (const id of ['#firmware-update', '#updates-toast-link']) {
    element(id).removeEventListener = element(id).addEventListener = () => {};
  }
  context.URL = URL;
  context.document.currentScript = {src: 'http://pandadesk.local/shared/ota.js'};
  context.document.createElement = () => ({});
  context.MutationObserver = class { observe() {} };
  vm.runInContext(otaScript, context);
  run('bindFirmwareCard(Promise.resolve())');
  return root.getElementById;
}

(async () => {
  const versions = page();
  for (const [candidate, installed, newer] of [
    ['1.10.0', '1.9.9', true], ['v2.0.0', '1.99.99', true], ['0.1.1', '0.1.0', true],
    ['0.1.0', 'v0.1.0', false], ['0.1.0+new', '0.1.0+old', false], ['0.1.0', '0.2.0', false],
    ['0.1.0', '0.1.0-rc.1', true], ['0.2.0-beta.1', '0.1.0', false],
    ['0.2.0', 'unknown', false], ['vNext', '0.1.0', false], ['01.2.0', '0.1.0', false],
    ['0.2.0', '0.2.0-01', false], ['999999999999999999999.0.0', '0.1.0', false],
    [null, '0.1.0', false], ['0.2.0', undefined, false]
  ]) {
    versions.context.candidate = candidate;
    versions.context.installed = installed;
    assert.equal(versions.run('isNewerVersion(candidate, installed)'), newer, `${candidate} vs ${installed}`);
  }

  const updates = page();
  updates.state();
  updates.element('#settings-toast').hidden = false;
  updates.element('#toast-message').textContent = 'Existing device error';
  await updates.run('checkForUpdates()');
  await updates.run('checkForUpdates()');
  assert.deepEqual(updates.requests.map(request => request.url), [deviceApi, api],
    'An unavailable device endpoint falls back to one browser check');
  assert.equal(updates.requests[1].options.credentials, 'omit');
  assert.equal(updates.requests[1].options.referrerPolicy, 'no-referrer');
  assert.equal(updates.timers.size, 0, 'No timeout or periodic timer remains after the check');
  assert.equal(updates.element('#firmware-update').hidden, false);
  assert.equal(updates.element('#firmware-update').href, releaseUrl);
  assert.match(updates.element('#firmware-update').title, /v2\.1\.0/);
  assert(!html.includes('filesystem'));
  assert.equal(updates.element('#updates-toast').hidden, false);
  assert.equal(updates.element('#updates-toast-link').href, releaseUrl);
  assert.equal(updates.element('#updates-toast-message').textContent, 'Update available: firmware v2.1.0.');
  assert.equal(updates.element('#settings-toast').hidden, false, 'Updates must not dismiss device errors');
  assert.equal(updates.element('#toast-message').textContent, 'Existing device error');
  updates.element('#updates-toast').hidden = true;
  updates.state();
  assert.equal(updates.element('#updates-toast').hidden, true, 'Keep a dismissed toast hidden');
  updates.state('2.1.0');
  assert.equal(updates.element('#firmware-update').hidden, true);
  assert.equal(updates.element('#updates-toast').hidden, true);

  const earlyRelease = page();
  await earlyRelease.run('checkForUpdates()');
  assert.equal(earlyRelease.element('#updates-toast').hidden, true, 'Wait for installed versions before notifying');
  earlyRelease.state();
  assert.equal(earlyRelease.element('#updates-toast').hidden, false, 'Arrival order of device/GitHub responses must not matter');

  for (const payload of [null, {}, {...release, draft: true}, {...release, prerelease: true},
    {...release, tag_name: 'v0.3.0-rc.1'}, {...release, assets: []}, {...release, assets: [
      asset('full', '2.1.0'), asset('streamdeck', '9.0.0'), asset('ota', 'invalid'),
      asset('ota', '2.2.0'), {...asset('ota', '2.1.0'), state: 'new'},
      {...asset('ota', '2.1.0'), size: 0}, {...asset('ota', '2.1.0'), name: 'PandaDesk_firmware_v2.1.0.bin'}, null
    ]}]) {
    const unavailable = page(payload);
    unavailable.state();
    await unavailable.run('checkForUpdates()');
    assert.equal(unavailable.element('#firmware-update').hidden, true);
    assert.equal(unavailable.element('#updates-toast').hidden, true);
  }
  for (const fetch of [async () => ({ok: false, status: 403}), async () => ({ok: false, status: 404}),
    async () => { throw new Error('Offline'); }, async () => ({ok: true, json: async () => { throw new Error('Invalid JSON'); }})]) {
    const failed = page();
    failed.state();
    failed.context.fetch = fetch;
    await failed.run('checkForUpdates()');
    assert.equal(failed.element('#updates-toast').hidden, true);
    assert.equal(failed.element('#firmware-update').hidden, true);
    assert.equal(failed.timers.size, 0);
  }
  const timeout = page();
  timeout.state();
  timeout.context.fetch = (url, options) => url === deviceApi
    ? Promise.resolve({ok: false, status: 404})
    : new Promise((resolve, reject) => {
      options.signal.addEventListener('abort', () => reject(new Error('Timed out')));
    });
  const checking = timeout.run('checkForUpdates()');
  await new Promise(setImmediate);
  const timer = [...timeout.timers.values()][0];
  assert.equal(timer.delay, 8000);
  timer.callback();
  await checking;
  assert.equal(timeout.element('#updates-toast').hidden, true);
  assert.equal(timeout.timers.size, 0);

  const directOffer = {state: 'available', tag: 'v3.0.0', notes: [
    '## Änderungen', '', '- **Fixed** `device`', '- https://github.com/derDeno/PandaDesk/pull/10',
    '', '<aside>Plain HTML</aside>', '![Screenshot](https://example.com/image.png)'
  ].join('\n')};
  assert(html.includes('src="shared/ota.js"'));
  const view = page(release, {state: 'no_asset', published_tag: 'v3.0.0'});
  view.state('2.0.6');
  const card = mountCard(view);
  await new Promise(setImmediate);
  assert.equal(card('firmware-current').textContent, '2.0.6');
  assert.equal(card('firmware-latest').textContent, 'v3.0.0');
  assert.equal(card('github-install').hidden, true);
  assert.equal(view.element('#firmware-update').hidden, true);
  assert.equal(view.element('#ota-fallback').hidden, true);
  view.context.fetch = async (url, options) => {
    view.requests.push({url, options});
    return {ok: true, json: async () => url.endsWith('/check') ? directOffer : {state: 'staged'}};
  };
  await card('github-refresh').onclick();
  assert.equal(view.element('#firmware-update').hidden, false);
  assert.equal(card('github-install').hidden, false);
  card('github-install').onclick();
  assert.equal(card('release-dialog').open, true);
  assert.match(card('release-notes').innerHTML, /<h2>Änderungen<\/h2>/);
  assert.equal(view.requests.length, 2);
  await card('release-confirm').onclick();
  assert.deepEqual(view.requests.map(r => r.url), [deviceApi, deviceApi + '/check', deviceApi, '/api/v1/device/restart']);
  assert.equal(view.requests[2].options.body, directOffer.tag);

  for (const reinstall of [false, true]) {
    const direct = page(release, {...directOffer, reinstall});
    await direct.run('checkForUpdates()');
    assert.deepEqual(direct.requests.map(request => request.url), [deviceApi]);
    assert.equal(direct.element('#github-update').hidden, false);
    assert.equal(direct.element('#firmware-update').hidden, reinstall);
    assert.equal(direct.element('#github-update').textContent, reinstall ? 'Reinstall' : 'Update');
    assert.equal(direct.element('#github-update').className, reinstall ? '' : 'primary-button');
    direct.run('showReleasePreview()');
    assert(direct.element('#release-dialog').open);
    assert.equal(direct.element('#release-install').textContent, reinstall ? 'Reinstall' : 'Update');
    const notes = direct.element('#release-notes').innerHTML;
    assert.match(notes, /<h2>Änderungen<\/h2>/);
    assert.match(notes, /<ul>\s*<li><strong>Fixed<\/strong> <code>device<\/code><\/li>/);
    assert.match(notes, /href="https:\/\/github\.com\/derDeno\/PandaDesk\/pull\/10" target="_blank" rel="noopener noreferrer"/);
    assert.match(notes, /&lt;aside&gt;Plain HTML&lt;\/aside&gt;/);
    assert(!notes.includes('<img'));
    assert.equal(direct.element('#release-no-notes').hidden, true);
    assert.equal(direct.requests.length, 1, 'Previewing notes must not start installation');

    direct.context.fetch = async (url, options) => {
      direct.requests.push({url, options});
      return {ok: true, json: async () => ({state: options.method === 'POST' ? 'installing' : 'staged'})};
    };
    const installing = direct.run('installGithubRelease()');
    await new Promise(setImmediate);
    const [pollId, poll] = [...direct.timers.entries()][0];
    direct.timers.delete(pollId);
    poll.callback();
    await installing;
    assert.deepEqual(direct.requests.slice(1).map(request => request.url), [
      deviceApi, deviceApi, '/api/v1/device/restart'
    ]);
    assert.equal(direct.requests[1].options.body, directOffer.tag);
    assert.equal(direct.requests[1].options.headers['Content-Type'], 'application/octet-stream');
    assert.equal(direct.element('#install-progress').value, 100);
    assert.match(direct.element('#update-message').textContent, /installed successfully/);
  }
  const manual = page(release, {...directOffer, reinstall: true});
  await manual.run('checkForUpdates()');
  assert.equal(manual.element('#github-update-actions').hidden, false);
  manual.context.fetch = async (url, options) => {
    manual.requests.push({url, options});
    return {ok: true, json: async () => options.method === 'POST'
      ? {state: 'checking'} : {...directOffer, tag: 'v3.1.0', reinstall: false}};
  };
  const rechecking = manual.run('checkForUpdates(true)');
  await manual.run('checkForUpdates(true)');
  await new Promise(setImmediate);
  assert.equal(manual.element('#github-update-check').disabled, true);
  assert.equal(manual.element('#github-update').hidden, true);
  assert.equal(manual.element('#github-update-status').textContent, 'Checking GitHub for firmware…');
  const [pollId, poll] = [...manual.timers.entries()][0];
  manual.timers.delete(pollId);
  poll.callback();
  await rechecking;
  assert.deepEqual(manual.requests.map(request => request.url), [deviceApi, deviceApi + '/check', deviceApi]);
  assert.equal(manual.requests[1].options.method, 'POST');
  assert.equal(manual.requests[1].options.headers['Content-Type'], 'application/json');
  assert.equal(manual.element('#github-update-check').disabled, false);
  assert.equal(manual.element('#github-update').textContent, 'Update');
  assert.equal(manual.element('#github-update-status').textContent, 'Firmware v3.1.0 is available');
  assert.match(html, /<label for="firmware-file"[^>]*>OTA file<\/label>\s*<p id="firmware-file-help"/);
  assert(!html.includes('v2.x.x-ota'));
  console.log('Update checks passed: shared OTA card, incompatible releases, legacy notices, GitHub previews, manual checks, installation, polling and restart.');
})().catch(error => { console.error(error); process.exitCode = 1; });
