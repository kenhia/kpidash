// Pull the mock-up's samples out as JSON records (sprint 054).
const fs = require('fs');
const [,, html, outdir] = process.argv;
const src = fs.readFileSync(html, 'utf8');
const json = src.match(/<script type="application\/json" id="samples">([\s\S]*?)<\/script>/)[1];
const samples = JSON.parse(json);
const body = src.match(/function sketches\(\) \{[\s\S]*?\n\}\n/)[0];
const sketches = new Function(body + '; return sketches();')();
const tpl = samples.quiet;
for (const [k, v] of Object.entries(sketches))
  samples[k] = { ts: tpl.ts, expected_refresh_s: tpl.expected_refresh_s, ...v };
for (const [k, v] of Object.entries(samples))
  fs.writeFileSync(`${outdir}/${k}.json`, JSON.stringify(v));
console.log(Object.keys(samples).join(' '));
