package main

import (
	"encoding/json"
	"testing"

	"github.com/spec8472/xiaomi-viewer/bridge/internal/cloud"
)

func decodeLockResponse(t *testing.T, b []byte) map[string]any {
	t.Helper()
	var got map[string]any
	if err := json.Unmarshal(b, &got); err != nil {
		t.Fatal(err)
	}
	return got
}

func TestLockResponseMarksABatteryCamera(t *testing.T) {
	b := lockResponse(okResponse(map[string]any{"vendor": "cs2"}),
		cloud.LockPower{Main: 42, Backup: 97, MainIn: true})
	got := decodeLockResponse(t, b)
	if got["ok"] != true || got["on_battery"] != true || got["battery"] != float64(42) ||
		got["battery_backup"] != float64(97) || got["vendor"] != "cs2" ||
		got["sleeping"] != nil || got["battery_removed"] != nil {
		t.Fatalf("success: %s", b)
	}

	b = lockResponse(okResponse(nil), cloud.LockPower{Main: -1, Backup: -1, MainIn: true})
	got = decodeLockResponse(t, b)
	if _, has := got["battery"]; has {
		t.Fatalf("an unknown level must be left out: %s", b)
	}
	if _, has := got["battery_backup"]; has {
		t.Fatalf("an unknown level must be left out: %s", b)
	}
}

func TestLockResponseMarksASleepingPeephole(t *testing.T) {
	power := cloud.LockPower{Main: 1, Backup: -1, MainIn: true}
	for _, message := range []string{"xiaomi: rpc response code error", "xiaomi: device offline"} {
		b := lockResponse(errString("%s", message), power)
		got := decodeLockResponse(t, b)
		if got["ok"] != false || got["sleeping"] != true || got["on_battery"] != true {
			t.Fatalf("%q: %s", message, b)
		}
	}

	b := lockResponse(errString("bridge: vendor cs2: dial timeout"), power)
	if decodeLockResponse(t, b)["sleeping"] != nil {
		t.Fatalf("a network failure is not sleep: %s", b)
	}
}

func TestLockResponseCarriesItsFlags(t *testing.T) {
	b := lockResponse(errString("bridge: the peephole battery is at 5%%; charge the lock"),
		cloud.LockPower{Main: 5, Backup: -1, MainIn: true}, "low_battery")
	got := decodeLockResponse(t, b)
	if got["low_battery"] != true || got["battery"] != float64(5) || got["ok"] != false {
		t.Fatalf("%s", b)
	}

	b = lockResponse(errString("bridge: the lock's main battery, which powers the peephole, is out"),
		cloud.LockPower{Main: -1, Backup: 99, MainIn: false}, "battery_removed", "sleeping")
	got = decodeLockResponse(t, b)
	if got["battery_removed"] != true || got["sleeping"] != true ||
		got["battery_backup"] != float64(99) || got["battery"] != nil {
		t.Fatalf("%s", b)
	}
}
