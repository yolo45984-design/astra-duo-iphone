// Essai de l'interface web iPhone dans Chromium : rendu à la taille de
// l'iPhone 18 Pro Max (440 × 956 points, portrait et paysage) avec les
// marges de l'île dynamique simulées, et actions envoyées au pont natif.
const { chromium } = require('/opt/npm-tools/node_modules/playwright');
const path = require('path');
const web = path.resolve(__dirname, '../AstraDuo/Web/index.html');
let failures = 0, assertions = 0;
function check(cond, msg) { assertions++; if (!cond) { failures++; console.log('ÉCHEC', msg); } }
const library = { busy: false, freeBytes: 412e9, deviceName: 'iPhone 18 Pro Max', jit: false,
  jitStatus: "JIT inactif : ouvre Astra Duo depuis StikDebug pour l'activer.",
  games: [
    { id: 'a1', title: 'Mario Kart DS', system: 'ds', size: 33554432, favorite: true, lastPlayed: 1764660000000 },
    { id: 'b2', title: 'Pokémon Y', system: '3ds', size: 2147483648, favorite: false },
    { id: 'c3', title: 'Super Mario Sunshine', system: 'gc', size: 1459978240, favorite: false, lastPlayed: 1764600000000 },
    { id: 'd4', title: 'Pokémon Émeraude', system: 'gba', size: 16777216, favorite: false },
    { id: 'e5', title: 'Tetris', system: 'gb', size: 32768, favorite: false, missing: true },
  ] };
(async () => {
  const browser = await chromium.launch();
  for (const [w, h, name, safe] of [[440, 956, 'portrait', [62, 34, 0, 0]], [956, 440, 'paysage', [0, 21, 62, 62]]]) {
    const page = await browser.newPage({ viewport: { width: w, height: h }, deviceScaleFactor: 2, hasTouch: true, isMobile: true });
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    await page.addInitScript(() => { window.posted = []; window.Astra = { post: (a, p) => window.posted.push([a, JSON.parse(p)]) }; });
    await page.goto('file://' + web);
    await page.addStyleTag({ content: `:root{--sat:${safe[0]}px;--sab:${safe[1]}px;--sal:${safe[2]}px;--sar:${safe[3]}px}` });
    await page.evaluate(lib => window.receiveLibrary(lib), library);
    check(errors.length === 0, `${name} : erreurs JavaScript ${errors.join(' | ')}`);
    const cards = await page.$$eval('.game-card', els => els.length);
    check(cards === 5, `${name} : 5 jeux affichés (${cards})`);
    const text = await page.evaluate(() => document.body.innerText);
    check(!/PS3|PlayStation|Wii U|Switch|RPCSX|Cemu|Eden/i.test(text), `${name} : aucune mention des moteurs retirés`);
    check(/IPHONE 18 PRO MAX/.test(text), `${name} : édition iPhone affichée`);
    const header = await page.$eval('header', e => e.getBoundingClientRect().top);
    check(header >= safe[0] - 0.5, `${name} : en-tête sous l'île dynamique (${header})`);
    const menuBtn = await page.$eval('#mobileMenu', e => { const r = e.getBoundingClientRect(); return [r.left, r.right, getComputedStyle(e).display]; });
    check(menuBtn[2] !== 'none' && menuBtn[0] >= safe[2] - 0.5, `${name} : menu visible dans la zone sûre ${menuBtn}`);
    await page.screenshot({ path: `/tmp/astra-ui-${name}.png` });
    // Actions vers le pont natif
    await page.click('.game-card:nth-child(1) .game-open');
    await page.click('[data-more="c3"]');
    check(await page.$eval('#gcCompatChoice', e => !e.hidden), `${name} : compatibilité GameCube proposée`);
    check(await page.$eval('#threeDSModeChoice', e => e.hidden), `${name} : mode 3DS masqué pour la GameCube`);
    await page.click('#gcCompatChoice');
    await page.click('[data-more="b2"]');
    check(await page.$eval('#threeDSModeChoice', e => !e.hidden), `${name} : mode 3DS proposé`);
    await page.click('#threeDSModeChoice');
    await page.click('#mobileMenu');
    await page.click('#navigationDialog [data-filter="gc"]');
    const gcCards = await page.$$eval('.game-card', els => els.length);
    check(gcCards === 1, `${name} : filtre GameCube (${gcCards})`);
    await page.click('#mobileMenu');
    await page.click('#mobileSettings');
    await page.screenshot({ path: `/tmp/astra-ui-${name}-reglages.png` });
    const dlg = await page.$eval('#settingsDialog', e => { const r = e.getBoundingClientRect(); return [r.top, r.bottom]; });
    check(dlg[0] >= safe[0] && dlg[1] <= h - safe[1] + 0.5, `${name} : réglages dans la zone sûre ${dlg}`);
    await page.click('#jitHelp');
    await page.click('#export');
    const posted = await page.evaluate(() => window.posted);
    const actions = posted.map(p => p[0]);
    check(JSON.stringify(actions) === JSON.stringify(['play', 'play', 'threeDSMode', 'jitHelp', 'export']), `${name} : actions ${actions}`);
    check(posted[0][1].id === 'a1' && posted[0][1].resume === true, `${name} : lancement avec reprise`);
    check(posted[1][1].gcCompatibility === true && posted[1][1].resume === false, `${name} : lancement compatibilité`);
    await page.close();
  }
  await browser.close();
  console.log(`Interface web : ${assertions} assertions, ${failures} échec(s)`);
  process.exit(failures ? 1 : 0);
})();
