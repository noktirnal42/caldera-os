#!/bin/zsh
# Runs every QEMU end-to-end test one at a time (they share ports and kill QEMU between runs) and prints one result line each, then a summary.
# usage: zsh tools/test-qemu-all.sh [name ...]   (names are the test-NAME.sh files; none = all except the ones that need the real internet)
# Needs a finished `zsh tools/build-arm64.sh`. test-github-release is only run when named (it pulls the real GitHub release).
cd "${0:A:h}/.."
names=("$@")
if [[ ${#names} == 0 ]]; then
  names=(net rng clock time ipv6 httpd update update-https https tether kernel-update loader-update ab input gui roles term files edit settings calc mon shot view pkg pci gic smp install install-boot install-ui install-slots setup launch usb usb-hub usb-hotplug usb-storage)
fi
pass=0; fail=0; failed=()
for n in $names; do
  pkill -f qemu-system-aarch64 2>/dev/null; sleep 1
  t0=$SECONDS; log="build/qemu-all-$n.log"
  zsh tools/test-$n.sh > "$log" 2>&1; rc=$?
  if [[ $rc == 0 ]] && ! grep -aq "^FAIL" "$log"; then print "PASS  $n  ($((SECONDS - t0)) s)"; ((pass++)); else print "FAIL  $n  (exit $rc, $((SECONDS - t0)) s; see $log)"; ((fail++)); failed+=($n); fi
done
pkill -f qemu-system-aarch64 2>/dev/null
print "QEMU suites: $pass passed, $fail failed${failed:+ (${failed})}"
exit $((fail > 0))
