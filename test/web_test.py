#!/usr/bin/env python3
"""Drives the board's web page in Chrome against test/web_mock.py with real firmware files:
    python3 test/web_test.py rigdeck.bin [wifi-chip.bin] [nano.bin]
Screenshots go to test/out/web/. Also checks that docs/fwcheck.js is the same file as main/web/fwcheck.js."""
import asyncio, filecmp, os, shutil, subprocess, sys, time
from playwright.async_api import async_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "test/out/web")
CARD = "/tmp/md_card_test"
fails = 0
def check(c, what):
    global fails
    print(("ok   " if c else "FAIL ") + what)
    fails += 0 if c else 1

async def main(bins):
    async with async_playwright() as p:
        b = await p.chromium.launch(executable_path=os.environ.get("CHROME", "/usr/bin/google-chrome"), args=["--no-sandbox"])
        pg = await b.new_page(viewport={"width": 1000, "height": 1000})
        errs = []
        pg.on("pageerror", lambda e: errs.append(str(e)))
        pg.on("dialog", lambda d: asyncio.ensure_future(d.accept()))
        await pg.goto("http://localhost:8766/"); await pg.wait_for_timeout(800)
        check("192.168.1.57" in await pg.inner_text("#wifi"), "Wi-Fi status shown")
        await pg.set_input_files("#pick", bins); await pg.wait_for_timeout(2500)
        heads = await pg.eval_on_selector_all(".up .head", "e => e.map(x => x.textContent)")
        print("     checks:", heads)
        check(any("Ready for the card" in h for h in heads), "RigDeck image passes the check")
        if len(bins) > 1: check(any("cannot start" in h for h in heads), "Wi-Fi chip image refused")
        await pg.screenshot(path=OUT + "/1_checked.png", full_page=True)
        # put RigDeck on the card with a tile name (the last added box is at the bottom: RigDeck is the first file)
        boxes = await pg.query_selector_all(".up")
        rd = boxes[-1]
        await (await rd.query_selector("input[id^=fn]")).fill("RigDeck.bin")
        await (await rd.query_selector("input[id^=ft]")).fill("RigDeck")
        await (await rd.query_selector("input[id^=fd]")).fill("FT8 / FT4 station, logger and control head.")
        await (await rd.query_selector("button[id^=go]")).click()
        await pg.wait_for_timeout(2500)
        msg = await (await rd.query_selector("span[id^=fm]")).inner_text()
        print("     upload:", msg)
        check("on the card" in msg, "upload reported done")
        check("sent or written again" in msg, "damaged pieces were sent again")
        check(filecmp.cmp(bins[0], CARD + "/RigDeck.bin", shallow=False), "file on the card is byte-identical")
        check(open(CARD + "/RigDeck.txt").read().startswith("RigDeck\nFT8"), "name file written")
        await pg.wait_for_timeout(500)
        titles = await pg.eval_on_selector_all(".fw .t", "e => e.map(x => x.textContent)")
        check("RigDeck" in titles, "listed on the card")
        await pg.screenshot(path=OUT + "/2_listed.png", full_page=True)
        # rename on the tile
        await pg.click(".fw:has-text('RigDeck') button[data-a=edit]")
        await pg.fill("input[id^=et]", "RigDeck 1.1.38")
        await pg.click("button[data-a=save]"); await pg.wait_for_timeout(1200)
        check(open(CARD + "/RigDeck.txt").read().startswith("RigDeck 1.1.38"), "tile name changed")
        # start on the board -> banner
        await pg.click(".fw:has-text('RigDeck 1.1.38') button[data-a=start]"); await pg.wait_for_timeout(3200)
        check(await pg.is_visible("#banner"), "starting banner shown")
        await pg.screenshot(path=OUT + "/3_starting.png")
        # Wi-Fi
        await pg.fill("#ssid", "NewNet"); await pg.fill("#pass", "secret123"); await pg.click("#wsave"); await pg.wait_for_timeout(600)
        check("NewNet" in await pg.inner_text("#wmsg"), "Wi-Fi setting sent")
        # delete
        await pg.click(".fw:has-text('RigDeck 1.1.38') button[data-a=del]"); await pg.wait_for_timeout(1000)
        check(not os.path.exists(CARD + "/RigDeck.bin"), "deleted")
        # the log download
        async with pg.expect_download() as dl:
            await pg.click("a[href='/log.txt']")
        d = await dl.value
        check(d.suggested_filename == "multideck-log.txt", "log downloads as multideck-log.txt")
        # phone width
        await pg.set_viewport_size({"width": 390, "height": 900}); await pg.wait_for_timeout(300)
        await pg.screenshot(path=OUT + "/4_phone.png", full_page=True)
        check(not errs, "no script errors " + str(errs))
        await b.close()

if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    check(filecmp.cmp(ROOT + "/main/web/fwcheck.js", ROOT + "/docs/fwcheck.js", shallow=False), "docs/fwcheck.js matches main/web/fwcheck.js")
    shutil.rmtree(CARD, ignore_errors=True)
    srv = subprocess.Popen([sys.executable, ROOT + "/test/web_mock.py", "8766", CARD])
    time.sleep(1)
    try: asyncio.run(main(sys.argv[1:]))
    finally: srv.terminate()
    print("web_test: %d failed" % fails)
    sys.exit(1 if fails else 0)
