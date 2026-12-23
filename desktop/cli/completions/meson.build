foreach _desktop_program : ['pollen-desktop', 'pollen-msg', 'pollen-theme']
  foreach _desktop_completion : [
    ['bash', _desktop_program, 'bash-completion/completions'],
    ['zsh', '_' + _desktop_program, 'zsh/site-functions'],
    ['fish', _desktop_program + '.fish', 'fish/vendor_completions.d'],
  ]
    configure_file(
      input: _desktop_completion[0] + '.in',
      output: _desktop_completion[1],
      configuration: {'program': _desktop_program, 'function': _desktop_program.replace('-', '_')},
      install_dir: get_option('datadir') / _desktop_completion[2],
      install_tag: 'pollen-desktop',
    )
  endforeach
endforeach
