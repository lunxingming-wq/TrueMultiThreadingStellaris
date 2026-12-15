// Node 18+. Generate a self-contained offline page from the verified presets.
'use strict'
const fs=require('node:fs'),crypto=require('node:crypto'),path=require('node:path')
const read=file=>fs.readFileSync(path.join(__dirname,file),'utf8')
const dir='../presets-120-13490f/'
const hashes=read(dir+'SHA256SUMS.txt').split(/\r?\n/)
const templates=['G','I'].map(id=>{
 const file='config/'+id+'.ini',text=read(dir+file)
 if(!hashes.includes(crypto.createHash('sha256').update(text).digest('hex')+'  '+file))throw Error('Unexpected preset '+id)
 return text
})
const js=[read('../game-time.js'),read('pair.js'),'const templates = '+JSON.stringify(templates).replaceAll('<','\\u003c'),read('ui.js')].join('\n;\n')
if(/<\/script/i.test(js))throw Error('Invalid script')
const html=read('page.html').replace('/*INLINE*/',()=>js)
fs.writeFileSync(path.join(__dirname,'Stellaris-Boot-Sim.html'),html)