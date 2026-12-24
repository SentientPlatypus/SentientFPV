// Central Park's trees and water bodies from Valdrada's baked data (OpenStreetMap, ODbL 1.0; NAIP canopy, public domain),
// written as Content/WarData/ValdradaPark.txt for the runtime streamer. Run: node export_park.mjs <valdrada repo> <out file>
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
const [repo, out] = process.argv.slice(2);
const load = (f) => import(pathToFileURL(path.resolve(repo, 'client/src/city', f)));
const { CP_TREES } = await load('cpFloraData.js');
const { WATER } = await load('cpLandData.js');
const { CP_PARK } = await load('cpFloraData.js');
const lines = [];
// L the park outline
lines.push('L ' + CP_PARK.map((v) => v / 10).join(' '));
// T x z height (tile frame, metres: x east, z south)
for (let i = 0; i < CP_TREES.length; i += 4) lines.push(`T ${CP_TREES[i] / 10} ${CP_TREES[i + 1] / 10} ${CP_TREES[i + 2] / 10}`);
// W ring of a water body (x z pairs); H rings are its islands
for (const w of WATER) {
  lines.push('W ' + w.outer.join(' '));
  for (const h of w.holes || []) lines.push('H ' + h.join(' '));
}
fs.writeFileSync(out, lines.join('\n') + '\n');
console.log(lines.length, 'lines', WATER.length, 'water bodies');
