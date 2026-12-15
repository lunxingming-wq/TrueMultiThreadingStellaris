// Rebuild the offline page with Node.js 18+. Embed only the four automatic v1.2.0 templates.
'use strict'
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const read = file => fs.readFileSync(path.join(__dirname,file),'utf8')
const dir = '../presets-120-13490f/'
const sums = read(dir+'SHA256SUMS.txt')
const templates = {}
for (const id of 'EFGI') {
    const file = 'config/'+id+'.ini'
    const content = read(dir+file)
    const sha = crypto.createHash('sha256').update(content).digest('hex')
    if (!sums.split(/\r?\n/).includes(sha+'  '+file)) throw new Error('Template changed '+file)
    templates[id] = content
}
const source = [read('../game-time.js'), read('tuner.js'),
    'const templates = '+JSON.stringify(templates).replaceAll('<','\\u003c'),read('ui.js')].join('\n;\n')
if (/<\/script/i.test(source)) throw new Error('Unexpected script terminator')
const html = read('page.html').replace('/*INLINE*/',()=>source)
fs.writeFileSync(path.join(__dirname,'Stellaris-Multicore.html'),html)
console.log('Offline page built, '+Buffer.byteLength(html)+' bytes')
