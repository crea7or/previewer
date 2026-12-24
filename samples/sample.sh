#!/bin/bash
# Builds everything
set -euo pipefail
name="${1:-world}" count=3

greet() {
  local text='single "quotes"'
  echo "Hello $name, $(date +"%Y") and $text"
}

if [ $# -gt 0 ] && [[ -f "$1" ]]; then
  for file in *.txt; do greet "$file"; done
fi
cat <<EOT
it's a here-document with "text"
EOT
exit 0
