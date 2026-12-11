set -eu
E=verify/equiv; B="$PWD/$E/build"
mkdir -p "$B"
CF="-std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Ic1"
clang $CF c1/paxos.c c1/hash.c $E/equiv_replay.c -o "$B/equiv_replay"
clang $CF c1/paxos.c c1/hash.c $E/equiv_eq.c -o "$B/equiv_eq"
for S in S0 S1a; do
  EQUIV_SCENARIO=$S EQUIV_OUT="$B/t_$S.txt" EQUIV_PATHS="$B/t_$S.paths" EQUIV_EQ="$B/t_$S.eq" "$B/equiv.test" -test.run '^TestEquivScenario$' -test.count=1 | grep -E 'EQUIV_(PATHS|EQ)'
  "$B/equiv_C1" "$B/t_$S.txt" "$B/t_${S}_C1.txt"
  st=0; /usr/bin/time -p "$B/equiv_replay" "$B/t_$S.paths" "$B/t_${S}_C1.txt" || st=$?; echo "replay_exit=$st"
  st=0; "$B/equiv_eq" "$B/t_$S.eq" || st=$?; echo "eq_exit=$st"
done
ls -la "$B"/*.paths "$B"/*.eq
