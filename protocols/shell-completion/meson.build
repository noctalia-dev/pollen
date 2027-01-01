# Each program that answers `complete`, with the package that installs its scripts.
_completion_programs = {}
if build_desktop
  _completion_programs += {
    'pollen-desktop': 'pollen-desktop', 'pollen-msg': 'pollen-desktop', 'pollen-theme': 'pollen-desktop',
  }
endif
if build_umbriel
  _completion_programs += {'umbriel': 'umbriel'}
endif
if build_luciole
  _completion_programs += {'luciole': 'luciole'}
endif

foreach _completion_program, _completion_package : _completion_programs
  _completion_config = {'program': _completion_program, 'function': _completion_program.replace('-', '_')}
  foreach _completion : [
    ['bash', _completion_program, 'bash-completion/completions'],
    ['zsh', '_' + _completion_program, 'zsh/site-functions'],
    ['fish', _completion_program + '.fish', 'fish/vendor_completions.d'],
  ]
    configure_file(
      input: _completion[0] + '.in',
      output: _completion[1],
      configuration: _completion_config,
      install_dir: get_option('datadir') / _completion[2],
      install_tag: _completion_package,
    )
  endforeach

  # Their `completions` command prints the installed scripts.
  if _completion_program in ['umbriel', 'luciole']
    _completion_scripts = {}
    foreach _completion_shell : ['bash', 'zsh', 'fish']
      _completion_script = import('fs').read(_completion_shell + '.in')
      foreach _completion_key, _completion_value : _completion_config
        _completion_script = _completion_script.replace('@' + _completion_key + '@', _completion_value)
      endforeach
      _completion_scripts += {_completion_shell.to_upper(): _completion_script}
    endforeach
    configure_file(
      input: 'scripts.h.in',
      output: _completion_program + '_completion_scripts.h',
      configuration: _completion_scripts,
    )
  endif
endforeach

shell_completion_dep = declare_dependency(include_directories: include_directories('.'))
