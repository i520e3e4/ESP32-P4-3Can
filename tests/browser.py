"""Optional offline Chrome check using a fresh temporary profile and file preview."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CHROME = os.getenv("CHROME") or shutil.which("chromium") or shutil.which("google-chrome") or (
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")
PROBE = """<script>
try {
  const dock = document.querySelector('.quick-dock');
  const buttons = [...dock.querySelectorAll('.q-btn')];
  function check(ok,what) { if (!ok) throw new Error(what); }
  check(innerWidth === Number(window.name), 'unexpected viewport ' + innerWidth);
  check(buttons.length === 4, 'button count');
  check(buttons.map(b => b.id).join('/')==='qAssist/qNag/qLane/qBatt','button order');
  check(buttons.every(b => b.offsetWidth && b.clientWidth >= b.scrollWidth - 1), 'button overflow');
  check(document.documentElement.scrollWidth <= window.innerWidth, 'horizontal overflow');
  check($('qLane').disabled && !$('qBatt').disabled, 'initial master');
  $('qAssist').click();
  check($('qLane').disabled && !$('swApChill').disabled && $('swAssist').getAttribute('aria-checked')==='true','master on');
  openView('ap');
  check(document.querySelector('#view-ap [role=switch]').id==='swAssist', 'first switch');
  $('swAssistChill').click();
  check($('swApChill').getAttribute('aria-checked')==='true','mirrored child');
  $('swAssist').click();
  check(S.cfg.apChill===1 && $('swApChill').disabled && document.querySelector('#segBrake button').disabled &&
        !$('qBatt').disabled, 'master suspends');
  closeView();
  $('qBatt').click();
  check(S.cfg.bPre && !S.cfg.assist,'independent battery');
  $('qBatt').click();
  check(!S.cfg.bPre, 'battery off');
  parent.postMessage('PASS','*');
} catch(e) { parent.postMessage(String(e),'*'); }
</script>"""


def main():
    with tempfile.TemporaryDirectory(prefix="p4-ui-") as tmp:
        fixture = Path(tmp) / "preview.html"
        src = (ROOT / "ui/dashboard.html").read_text()
        # Chrome can clamp the outer window on some platforms. Measure an
        # inner frame and run the unmodified file preview in its own document.
        (Path(tmp) / "page.html").write_text(src.replace("</body>", PROBE + "</body>"))
        for width in [360, 430, 1024]:
            fixture.write_text('<!doctype html><meta charset="utf-8"><script>window.onmessage='
                               'e=>document.documentElement.dataset.probe=e.data;</script>'
                               f'<iframe name="{width}" width="{width}" height="880" src="page.html"></iframe>')
            result = subprocess.run([
                CHROME, "--headless", "--no-first-run", "--no-default-browser-check",
                "--disable-background-networking", "--disable-sync", "--disable-extensions",
                "--disable-component-update", "--disable-gpu", "--disable-breakpad",
                "--host-resolver-rules=MAP * ~NOTFOUND", "--user-data-dir=" + str(Path(tmp) / "profile"),
                "--window-size=1100,940", "--virtual-time-budget=900", "--dump-dom", fixture.as_uri()],
                capture_output=True, text=True, timeout=30)
            probe = re.search(r'data-probe="([^"]*)"', result.stdout)
            if result.returncode or not probe or probe[1] != 'PASS':
                raise SystemExit(f"Chrome {width}: {probe[1] if probe else result.returncode} {result.stderr[-800:]}")
            print(f"PASS  Chrome offline preview, {width}px, shortcut layout and clicks")


if __name__ == "__main__":
    main()
