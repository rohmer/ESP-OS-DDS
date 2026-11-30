"""Verify pinned vendor files, public DDS API and local documentation links."""
import hashlib
import json
from pathlib import Path
import re


def main():
    component = Path(__file__).resolve().parents[1]
    upstream = json.loads((component / 'UPSTREAM.json').read_text())
    checked = 0
    for library in upstream['libraries']:
        assert len(library['commit']) == 40 and len(library['archive_sha256']) == 64
        directory = component / library['directory']
        assert directory.resolve().is_relative_to(component.resolve())
        assert 'Apache License' in (directory / 'LICENSE').read_text()
        for entry in library['files']:
            path = directory / entry['path']
            assert path.resolve().is_relative_to(directory.resolve())
            assert hashlib.sha256(path.read_bytes()).hexdigest() == entry['sha256'], str(path)
            checked += 1
    for name in ('Dds.h', 'dds/Client.h', 'dds/Cdr.h', 'dds/UdpTransport.h', 'uxr/client/config.h', 'ucdr/config.h'):
        assert (component / 'include' / name).is_file()
    assert 'MIT License' in (component / 'LICENSE.md').read_text()
    visited, links = set(), 0

    def visit(document):
        nonlocal links
        document = document.resolve()
        if document in visited:
            return
        visited.add(document)
        for target in re.findall(r'\[[^\]]+\]\(([^)]+)\)', document.read_text(encoding='utf-8')):
            if '://' in target or target.startswith('#'):
                continue
            path = (document.parent / target.split('#', 1)[0]).resolve()
            assert path.exists(), (document, target)
            links += 1
            if path.suffix == '.md':
                visit(path)
    visit(component / 'README.md')
    visit(component / 'tests/README.md')
    print(f'DDS_PACKAGE_OK pinned_files={checked} links={links} documents={len(visited)}')


if __name__ == '__main__':
    main()
