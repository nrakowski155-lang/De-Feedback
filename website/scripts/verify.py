"""Dependency-free checks for deployed files, anchors and stable download URLs."""
from html.parser import HTMLParser
from pathlib import Path
import json
import subprocess

root = Path(__file__).resolve().parents[2]
public = root / 'website/public'

class Page(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.links = []
        self.local = []
    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if 'id' in attrs:
            assert attrs['id'] not in self.ids, f"Duplicate ID: {attrs['id']}"
            self.ids.add(attrs['id'])
        if tag == 'a':
            self.links.append(attrs.get('href', ''))
        if tag in ('script', 'link'):
            value = attrs.get('src') or attrs.get('href', '')
            if value.startswith('/'):
                self.local.append(value)
        if tag == 'meta' and attrs.get('property') == 'og:image':
            self.local.append('/' + attrs['content'].rsplit('/', 1)[-1])

page = Page()
page.feed((public / 'index.html').read_text())
for link in page.links:
    if link.startswith('#') and len(link) > 1:
        assert link[1:] in page.ids, f'Missing anchor: {link}'
for resource in page.local:
    assert (public / resource.lstrip('/')).is_file(), f'Missing file: {resource}'
for package in ('De-Feedback-Installer.pkg', 'De-Feedback-Uninstall.pkg'):
    expected = f'https://github.com/nrakowski155-lang/De-Feedback/releases/latest/download/{package}'
    assert expected in page.links, f'Missing stable download: {package}'
config = json.loads((root / 'firebase.json').read_text())
assert set(config) == {'hosting'}, 'Only Hosting belongs in this deployment'
assert config['hosting']['site'] == 'de-feedback'
assert config['hosting']['public'] == 'website/public'
assert json.loads((root / '.firebaserc').read_text())['projects']['default'] == 'de-feedback'
subprocess.run(['node', '--check', str(public / 'app.js')], check=True)
print(f'PASS: local assets, {len(page.ids)} unique IDs, anchors, both latest download URLs, isolated Firebase target and JavaScript syntax.')
