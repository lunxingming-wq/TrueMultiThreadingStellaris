// SPDX-License-Identifier: MIT
'use strict'
const fs = require('node:fs')
const path = require('node:path')
const read = name=>fs.readFileSync(path.join(__dirname,name),'utf8').replace(/\r\n/g,'\n')
const html=read('page.html')
    .replace('/*__TIME__*/',()=>read('../game-time.js'))
    .replace('/*__STATS__*/',()=>read('stalls.js'))
if (!html.includes('function compare(') || !html.includes('function analyze(')) throw Error('Missing module')
fs.writeFileSync(path.join(__dirname,'Stellaris-Stall-Check.html'),html)
