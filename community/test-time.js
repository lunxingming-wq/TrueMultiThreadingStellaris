'use strict'
const assert = require('node:assert/strict')
const {serial,analyze} = require('./game-time.js')
const input = [
    'Game Date\tTime Unit\tSeconds',
    '2499.12.29 Day 0.01',
    '2499.12.30 Day 0.10',
    '2500.01.01 Day 1.25',
    '2500.01.01 Month 8.000',
    '2500.01.02 Day 1.00',
    '2500.01.03 Day 2.00'
].join('\r\n')
const result = analyze(input, '2499.12.29', '2500.01.02')
assert.equal(serial('2500.1.1') - serial('2499.12.30'), 1)
assert.equal(result.days,3)
assert.equal(result.peakRecord,'2500.01.01')
assert.equal(result.seconds,2.35)
assert.equal(result.over1000,1)
assert.equal(result.p50,1000)
assert.equal(result.p99,1250)
assert.equal(analyze(input).days,5)
assert.throws(()=>serial('2500.02.31'))
assert.throws(()=>analyze(input,'2499.12.27','2500.01.01'))
assert.throws(()=>analyze(input,'2500.01.01','2500.01.04'))
assert.throws(()=>analyze(input.replace('1.25','-1')))
assert.throws(()=>analyze(input.replace('1.25','NaN')))
assert.throws(()=>analyze(input.replace('Day 1.00','Week 1.00')))
assert.throws(()=>analyze(input+'\n2500.01.03 Day 0.1'))
assert.throws(()=>analyze(input,'2500.01.01','2500.01.01'))
assert.throws(()=>analyze(''))
console.log('Game-time tests passed')
