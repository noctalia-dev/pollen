function __pollen_msg_complete
    set -l tokens (commandline -opc)
    set -l current (string unescape -- (commandline -ct))
    set -l lines (pollen-msg complete -- $tokens[2..-1] "$current" 2>/dev/null)
    set -l code $status
    switch $code
        case 0
            string join \n -- $lines
        case 2 3
            set -l prefix (string match -r '^--[^=]+=' -- "$current")
            set -l value (string replace -r '^--[^=]+=' '' -- "$current")
            if test $code -eq 2
                __fish_complete_path "$value"
            else
                __fish_complete_command "$value"
            end | while read -l item
                printf '%s%s\n' "$prefix" "$item"
            end
    end
end
complete -c pollen-msg -f -a '(__pollen_msg_complete)'
