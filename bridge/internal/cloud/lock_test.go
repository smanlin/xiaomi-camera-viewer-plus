package cloud

import (
	"errors"
	"testing"
)

func TestParseLockBattery(t *testing.T) {
	cases := map[string]int{
		`[{"did":"1","siid":10,"piid":1,"value":1,"code":0}]`:   1,
		`[{"did":"1","siid":10,"piid":1,"value":63,"code":0}]`:  63,
		`[{"did":"1","siid":10,"piid":1,"code":-704040003}]`:    -1,
		`[{"did":"1","siid":10,"piid":1,"value":50,"code":-1}]`: -1,
		`[]`:       -1,
		`not json`: -1,
	}
	for in, want := range cases {
		if got := parseLockBattery([]byte(in)); got != want {
			t.Errorf("%s: got %d, want %d", in, got, want)
		}
	}
}

func TestIsDeviceAsleep(t *testing.T) {
	if !IsDeviceAsleep(errors.New("xiaomi: rpc response code error")) ||
		!IsDeviceAsleep(errors.New("xiaomi: device offline")) {
		t.Fatal("the cloud's answers for an unreachable device are sleep")
	}
	if IsDeviceAsleep(nil) || IsDeviceAsleep(errors.New("xiaomi: not signed in")) {
		t.Fatal("other failures are not sleep")
	}
}
