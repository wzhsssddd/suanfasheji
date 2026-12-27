// AI 辅助编写。用网页中的 Marathon 执行 MAX 操作，逐步核对盘面、消行与胜负。
// node tests/match_score.mjs trace.txt [trace2.txt ...] > matches.csv
// 设置 MATCH_ORIGIN=http://127.0.0.1:端口 后再实时复核发块并将每次请求耗时写到 stderr。
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';
import { strict as assert } from 'node:assert';

const html = readFileSync(new URL('../tetris.html', import.meta.url), 'utf8');
const script = id => html.split('<script id="' + id + '">')[1].split('</script>')[0];
const origin = process.env.MATCH_ORIGIN;
if (origin) assert.match(origin, /^http:\/\/127\.0\.0\.1:\d+$/);
const live = origin && runInNewContext(script('piece-policy') + '\nchoosePiece', {
    document: { getElementById: () => ({ textContent: '{"preview":0,"sevenBag":true}' }) },
    fetch: (path, options) => fetch(origin + path, options),
});

let next;
const Marathon = runInNewContext(script('engine') + '\nMarathon', {
    PREVIEW_COUNT: 0, USE_SEVEN_BAG: true, AbortController,
    choosePiece: async (state, signal) => {
        assert.equal(state.remainingBag.length, next.remaining);
        const piece = live && next.us >= 0 ? await live(state, signal) : next.piece;
        assert.equal(piece, next.piece);
        return piece;
    },
});

function parse(line) {
    const [id, mode, remaining, piece, path, us, reused, lines, status, board] = line.split(' ');
    return { id: +id, mode, remaining: +remaining, piece, path, us: +us, reused: +reused,
             lines: +lines, status, board };
}

async function replay(rows) {
    const { id, mode } = rows[0];
    const game = new Marathon(0, mode);
    // 锁定后先等下一条记录。原 spawnNext 包含 draw、七袋更新、出生及等待状态。
    const spawn = game.spawnNext.bind(game);
    game.spawnNext = () => {};
    game.mode = 'playing';
    let prefixScore = 0, dropPoints = 0, prefix = '';
    for (const [index, row] of rows.entries()) {
        assert.equal(game.mode, 'playing');
        assert.equal(row.id, id);
        assert.equal(row.mode, mode);
        next = row;
        const start = performance.now();
        await spawn();
        const ms = performance.now() - start;
        if (game.error) throw new Error(game.error);
        if (live && row.us >= 0)
            console.error([id, mode, index+1, 8-row.remaining, row.reused, ms.toFixed(4)].join(','));
        if (row.path === '-') {
            assert.equal(game.mode, 'over');
        } else {
            assert.equal(game.active.type, row.piece);
            assert.ok(row.path.endsWith('H'));
            const before = game.score;
            for (const key of row.path.slice(0, -1)) {
                switch (key) {
                    case 'L': assert.ok(game.move(-1,0)); break;
                    case 'R': assert.ok(game.move(1,0)); break;
                    case 'D': assert.ok(game.move(0,1,true)); break;
                    case 'S': while (game.move(0,1,true)) {} break;
                    case 'C': assert.ok(game.rotate(1)); break;
                    case 'A': assert.ok(game.rotate(-1)); break;
                    default: throw new Error('bad move ' + key);
                }
            }
            const preLock = game.score;
            const y = game.active.y;
            const active = game.active;
            game.drop();
            dropPoints += preLock - before + 2*(active.y - y);
        }
        assert.equal(game.lines, row.lines);
        assert.equal(game.mode, row.status);
        assert.equal(game.board.map(r => r.map(c => c ? '#' : '.').join('')).join(''), row.board);
        if (row.us < 0) {
            prefixScore = game.score;
            prefix += row.piece;
        }
    }
    assert.ok(['over','won'].includes(game.mode));
    assert.equal(prefix.length, id === 0 ? 0 : 7);
    console.log([id, mode, prefix, prefixScore, game.score, game.score-prefixScore,
                 game.score-dropPoints, game.lines, game.lockedCount, game.mode].join(','));
}

if (process.argv.length < 3) throw new Error('Expected trace file(s)');
console.log('id,mode,opening,opening_score,score,gain,score_without_drops,lines,pieces,result');
if (live) console.error('id,mode,turn,bag_position,reused,ms');
for (const file of process.argv.slice(2)) {
    const rows = [];
    for (const line of readFileSync(file, 'utf8').trim().split(/\r?\n/)) {
        const row = parse(line);
        rows.push(row);
        if (row.status !== 'playing') {
            await replay(rows);
            rows.length = 0;
        }
    }
    assert.equal(rows.length, 0, 'partial match');
}
