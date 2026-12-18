const eddie = require(require('path').join(__dirname, '../../tools/companion/static/eddie.js'));
const fs = require('fs');
const file = process.argv[2], mode = process.argv[3];
const text = fs.readFileSync(file, 'utf8');
if (mode === 'play') {
  for (const v of eddie.playFirst(eddie.parse(text))) console.log('0x' + v.toString(16));
} else { // write: read frames from a .hex file, print the Eddienput text
  const frames = text.trim().split('\n').slice(0, -1).map((l) => parseInt(l, 16));
  process.stdout.write(eddie.write(frames, ['random test']));
}
