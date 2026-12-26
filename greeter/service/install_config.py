"""Install the initial greetd configuration without replacing local configuration."""

import os
from pathlib import Path
import sys
import tempfile


source, target = map(Path, sys.argv[1:])
destdir = os.environ.get('DESTDIR')
if destdir:
    target = Path(destdir) / target.relative_to('/')
target.parent.mkdir(mode=0o755, parents=True, exist_ok=True)
if not os.path.lexists(target):
    with tempfile.NamedTemporaryFile(dir=target.parent) as temp:
        temp.write(source.read_bytes())
        temp.flush()
        os.fchmod(temp.fileno(), 0o644)
        try:
            os.link(temp.name, target)
        except FileExistsError:
            pass  # Another installer created the config first.
