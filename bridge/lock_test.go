package main

import (
	"encoding/json"
	"testing"
)

func TestLockResponseMarksABatteryCamera(t *testing.T) {
	var got map[string]any

	ok := lockResponse(okResponse(map[string]any{"vendor": "cs2"}), 42, "")
	if err := json.Unmarshal(ok, &got); err != nil {
		t.Fatal(err)
	}
	if got["ok"] != true || got["on_battery"] != true || got["battery"] != float64(42) ||
		got["vendor"] != "cs2" || got["sleeping"] != nil {
		t.Fatalf("success: %s", ok)
	}

	got = nil
	unknown := lockResponse(okResponse(nil), -1, "")
	if err := json.Unmarshal(unknown, &got); err != nil {
		t.Fatal(err)
	}
	if _, has := got["battery"]; has {
		t.Fatalf("an unknown charge must be left out: %s", unknown)
	}
}

func TestLockResponseMarksASleepingPeephole(t *testing.T) {
	for _, message := range []string{"xiaomi: rpc response code error", "xiaomi: device offline"} {
		var got map[string]any
		b := lockResponse(errString("%s", message), 1, "")
		if err := json.Unmarshal(b, &got); err != nil {
			t.Fatal(err)
		}
		if got["ok"] != false || got["sleeping"] != true || got["on_battery"] != true {
			t.Fatalf("%q: %s", message, b)
		}
	}

	var got map[string]any
	b := lockResponse(errString("bridge: vendor cs2: dial timeout"), 80, "")
	if err := json.Unmarshal(b, &got); err != nil {
		t.Fatal(err)
	}
	if got["sleeping"] != nil {
		t.Fatalf("a network failure is not sleep: %s", b)
	}
}

func TestLockResponseCarriesTheLowBatteryFlag(t *testing.T) {
	var got map[string]any
	b := lockResponse(errString("bridge: the peephole battery is at 5%%; charge the lock"), 5, "low_battery")
	if err := json.Unmarshal(b, &got); err != nil {
		t.Fatal(err)
	}
	if got["low_battery"] != true || got["battery"] != float64(5) || got["ok"] != false {
		t.Fatalf("%s", b)
	}
}
