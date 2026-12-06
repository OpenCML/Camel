// @ts-check
// This code is derived from the SOM benchmarks; the collection's authors and licence are recorded upstream at https://github.com/smarr/are-we-fast-yet
//
// Copyright (c) 2015-2016 Stefan Marr <git@stefan-marr.de>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the 'Software'), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED 'AS IS', WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

const { Benchmark } = require('./benchmark');

class Queens extends Benchmark {
  constructor() {
    super();

    this.freeMaxs = null;
    this.freeRows = null;
    this.freeMins = null;
    this.queenRows = null;
  }

  benchmark() {
    // One full search at this size: the count of every placement, as the Camel row counts them.
    return this.queens();
  }

  verifyResult(result) {
    return result === 14200;
  }

  queens() {
    this.freeRows = new Array(12).fill(true);
    this.freeMaxs = new Array(24).fill(true);
    this.freeMins = new Array(24).fill(true);
    this.queenRows = new Array(12).fill(-1);

    return this.placeQueen(0);
  }

  placeQueen(c) {
    let total = 0;
    for (let r = 0; r < 12; r += 1) {
      if (this.getRowColumn(r, c)) {
        this.queenRows[r] = c;
        this.setRowColumn(r, c, false);

        if (c === 11) {
          total += 1;
        } else {
          total += this.placeQueen(c + 1);
        }

        this.setRowColumn(r, c, true);
      }
    }
    return total;
  }

  getRowColumn(r, c) {
    return this.freeRows[r] && this.freeMaxs[c + r] && this.freeMins[c - r + 11];
  }

  setRowColumn(r, c, v) {
    this.freeRows[r] = v;
    this.freeMaxs[c + r] = v;
    this.freeMins[c - r + 11] = v;
  }
}

exports.newInstance = () => new Queens();
