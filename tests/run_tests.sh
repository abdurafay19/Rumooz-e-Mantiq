#!/usr/bin/env bash
set -u
cd "$(dirname "$0")"

rumooz=../build/rumooz
update=false
if [ "${1:-}" = "--update" ]
then
    update=true
fi

passed=0
failed=0
for source in *.rmz
do
    name=${source%.rmz}
    input=/dev/null
    arguments=()
    if [ -f "$name.in" ]
    then
        input=$name.in
    fi
    if [ -f "$name.args" ]
    then
        read -ra arguments < "$name.args"
    fi

    actual=$("$rumooz" ${arguments[@]+"${arguments[@]}"} "$source" < "$input" 2>&1; echo "exit code: $?")
    if $update
    then
        printf '%s\n' "$actual" > "$name.expected"
    fi

    if difference=$(diff "$name.expected" - <<< "$actual" 2>&1)
    then
        echo "PASS  $name"
        passed=$((passed + 1))
    else
        echo "FAIL  $name"
        echo "$difference"
        failed=$((failed + 1))
    fi
done

echo
echo "$passed passed, $failed failed"
[ "$failed" -eq 0 ] && [ "$passed" -gt 0 ]
