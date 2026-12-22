// Run the actual portal script with Wi-Fi and browser controls stubbed out.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const html = fs.readFileSync(path.join(__dirname, '../web/portal.html'), 'utf8');
const script = html.match(/<script>([\s\S]*?)<\/script>/)[1];
const elements = {};
function control() {
  return {
    children: [], append(child) { this.children.push(child); },
    replaceChildren() { this.children.length = 0; }, focus() { this.focused = true; }
  };
}
for (const name of ['form', 'button[type=submit]', '#networks', '#scan', '#ssid', '#password', '#status', '#done']) {
  elements[name] = control();
}
const $ = key => elements[key];
$('form').elements = [$('#scan'), $('#ssid'), $('#password'), $('button[type=submit]')];
const context = {document: {querySelector: $, createElement: control}};
vm.runInNewContext(script, context);

(async () => {
  context.fetch = async () => ({ok: false});
  await $('#scan').onclick();
  assert.match($('#status').textContent, /manually/);
  const ssid = '<office & home>';
  context.fetch = async url => {
    assert.equal(url, '/api/v1/settings/wifi/scan');
    return {ok: true, json: async () => [{ssid, locked: true, rssi: -47}, {ssid}, {ssid: 'Open', locked: false, rssi: -66}]};
  };
  await $('#scan').onclick();
  const buttons = $('#networks').children;
  assert.equal(buttons.length, 2);
  assert.equal(buttons[0].textContent, ssid);
  buttons[0].onclick();
  assert.equal($('#ssid').value, ssid);
  assert.equal($('#password').required, true);
  $('#password').value = 'a password';
  buttons[1].onclick();
  assert.equal($('#password').value, '');
  assert.equal($('#password').required, false);
  const submit = () => $('form').onsubmit({preventDefault() {}});
  context.fetch = async () => ({ok: false, json: async () => ({error: "wifi_connection_failed"})});
  await submit();
  assert.match($('#status').textContent, /Could not connect/);
  assert($('form').elements.every(el => !el.disabled));
  let request;
  context.fetch = async (url, options) => {
    request = {url, method: options.method, body: JSON.parse(options.body)};
    return {ok: true, json: async () => ({saved: true, rebooting: true})};
  };
  await submit();
  assert.deepEqual(request, {url: '/api/v1/settings/wifi', method: 'POST', body: {ssid: 'Open', password: ''}});
  assert($('form').hidden && !$('#done').hidden);
  console.log('Portal scan, SSID selection, retry and save checks passed.');
})().catch(error => { console.error(error); process.exitCode = 1; });
