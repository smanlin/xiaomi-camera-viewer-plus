package cloud

import (
	"errors"
	"testing"
)

func TestParseLockPower(t *testing.T) {
	cases := []struct {
		name string
		in   string
		want LockPower
	}{
		{
			// Measured on loock.lock.fcl201 with the main battery taken out:
			// the cloud still holds its last level, 1%.
			"main battery out",
			`[{"siid":10,"piid":1,"value":1,"code":0},{"siid":4,"piid":1003,"value":99,"code":0},{"siid":4,"piid":1034,"value":2,"code":0}]`,
			LockPower{Main: -1, Backup: 99, MainIn: false},
		},
		{
			"both in",
			`[{"siid":10,"piid":1,"value":63,"code":0},{"siid":4,"piid":1003,"value":98,"code":0},{"siid":4,"piid":1034,"value":3,"code":0}]`,
			LockPower{Main: 63, Backup: 98, MainIn: true},
		},
		{
			"backup out, charging",
			`[{"siid":10,"piid":1,"value":40,"code":0},{"siid":4,"piid":1003,"value":7,"code":0},{"siid":4,"piid":1034,"value":5,"code":0}]`,
			LockPower{Main: 40, Backup: -1, MainIn: true},
		},
		{
			"a single battery, no slots reported",
			`[{"siid":10,"piid":1,"value":55,"code":0},{"siid":4,"piid":1003,"code":-704040003},{"siid":4,"piid":1034,"code":-704040003}]`,
			LockPower{Main: 55, Backup: -1, MainIn: true},
		},
		{
			"slots without either bit are not believed",
			`[{"siid":10,"piid":1,"value":55,"code":0},{"siid":4,"piid":1034,"value":4,"code":0}]`,
			LockPower{Main: 55, Backup: -1, MainIn: true},
		},
		{"not json", `not json`, LockPower{Main: -1, Backup: -1, MainIn: true}},
	}
	for _, c := range cases {
		if got := parseLockPower([]byte(c.in)); got != c.want {
			t.Errorf("%s: got %+v, want %+v", c.name, got, c.want)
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
