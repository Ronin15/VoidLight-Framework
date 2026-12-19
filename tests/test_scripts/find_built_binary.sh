# Copyright (c) 2025 Hammer Forged Games, MIT License

find_built_binary() {
  local project_root="$1"
  local exe_name="$2"
  local newest=""
  local newest_mtime=-1
  local dir candidate mtime

  for dir in debug release profile releasesafe; do
    candidate="${project_root}/bin/${dir}/${exe_name}"
    if [[ -f "${candidate}" ]]; then
      if mtime=$(stat -c %Y "${candidate}" 2>/dev/null) && [[ "${mtime}" =~ ^[0-9]+$ ]]; then
        :
      else
        mtime=$(stat -f %m "${candidate}")
      fi
      if (( mtime > newest_mtime )); then
        newest="${candidate}"
        newest_mtime=${mtime}
      fi
    fi
  done

  if [[ -z "${newest}" ]]; then
    echo "Executable not found: ${exe_name}" >&2
    return 1
  fi

  printf '%s\n' "${newest}"
}
