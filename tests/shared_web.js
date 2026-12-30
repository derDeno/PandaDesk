const fs = require('node:fs');
const path = require('node:path');
const core = path.join(__dirname, '../managed_components/derdeno__pandacore');
exports.shared = name => fs.readFileSync(path.join(core, 'web/shared', name), 'utf8');
exports.pageScript = html => Array.from(html.matchAll(/<script(?: src="shared\/(device.js|setup.js)")?>([\s\S]*?)<\/script>/g),
  ([, name, inline]) => name ? exports.shared(name) : inline).join('\n');
