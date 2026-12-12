const modes = document.querySelectorAll('[data-mode]');
const line = document.querySelector('#spectrum-line');
const area = document.querySelector('#spectrum-area');
const markers = document.querySelector('#notch-markers');
const status = document.querySelector('#filter-status');
function drawSpectrum(mode) {
  const points = [];
  for (let x = 40; x <= 620; x += 2) {
    const baseline = 163 + 21 * Math.sin(x * 0.024) + 10 * Math.sin(x * 0.12) + 5 * Math.sin(x * 0.51);
    let y = baseline;
    for (const [center, height] of [[238, 118], [401, 96], [522, 74]]) {
      y -= height * Math.exp(-(((x - center) / 8) ** 2));
      if (mode !== 'off') y += (height + 17) * Math.exp(-(((x - center) / 5) ** 2));
    }
    points.push(`${x},${Math.min(222, Math.max(24, y)).toFixed(1)}`);
  }
  const curve = `M${points.join(' L')}`;
  line.setAttribute('d', curve);
  area.setAttribute('d', `${curve} L620,230 L40,230 Z`);
  markers.style.display = mode === 'off' ? 'none' : '';
  status.textContent = mode === 'off' ? 'Filter deaktiviert' : mode === 'hunt' ? 'Hunt · 3 Filter gesetzt' : '3 aktive Filter';
  document.querySelector('#spectrum').setAttribute('aria-label', mode === 'off' ? 'Beispielspektrum mit drei ungefilterten Frequenzspitzen' : 'Beispielspektrum mit drei schmalen Notch-Filtern');
}
for (const button of modes) button.addEventListener('click', () => {
  for (const other of modes) other.setAttribute('aria-pressed', String(other === button));
  drawSpectrum(button.dataset.mode);
});
drawSpectrum('dynamic');
const privacy = document.querySelector('#privacy');
document.querySelector('#privacy-open').addEventListener('click', () => privacy.showModal());
document.querySelector('#privacy-close').addEventListener('click', () => privacy.close());
privacy.addEventListener('click', event => { if (event.target === privacy) { const box = privacy.getBoundingClientRect(); if (event.clientX < box.left || event.clientX > box.right || event.clientY < box.top || event.clientY > box.bottom) privacy.close(); } });
// Enhancement only: downloads always work with plain HTML, even without the API.
async function loadRelease() {
  try {
    const response = await fetch('https://api.github.com/repos/nrakowski155-lang/De-Feedback/releases/latest', { signal: AbortSignal.timeout(6000), headers: { Accept: 'application/vnd.github+json' } });
    if (!response.ok) return;
    const release = await response.json();
    const packages = ['De-Feedback-Installer.pkg', 'De-Feedback-Uninstall.pkg'];
    if (!packages.every(name => release.assets?.some(asset => asset.name === name))) return;
    const dates = release.assets.filter(asset => packages.includes(asset.name)).map(asset => Date.parse(asset.updated_at)).filter(Number.isFinite);
    if (!dates.length) return;
    const updated = new Intl.DateTimeFormat('de-DE', { day: 'numeric', month: 'long', year: 'numeric', timeZone: 'Europe/Berlin' }).format(Math.max(...dates));
    document.querySelector('#release-info').textContent = `Pakete aktualisiert am ${updated}`;
  } catch { /* The static compatibility information remains available. */ }
}
loadRelease();
