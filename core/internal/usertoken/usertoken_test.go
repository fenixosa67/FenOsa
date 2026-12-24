// FenOsa · 2026-12-23 · GPL-3.0

package usertoken

import (
	"slices"
	"testing"
)

func TestOrderSessions(t *testing.T) {
	tests := []struct {
		candidates, want []uint32
	}{
		{[]uint32{2, 1, 1, 2, 3}, []uint32{2, 1, 3}},
		{[]uint32{0, 1, 0, 1}, []uint32{1}}, // the core is a service
		{[]uint32{0, noSession}, nil},
		{nil, nil},
	}
	for _, test := range tests {
		if got := orderSessions(test.candidates...); !slices.Equal(got, test.want) {
			t.Errorf("orderSessions(%v) = %v, want %v", test.candidates, got, test.want)
		}
	}
}

func TestOrderShells(t *testing.T) {
	shells := []shell{{10, 3, true}, {11, 1, true}, {12, 1, true}, {13, 0, false}, {14, 7, true}}
	tests := []struct {
		sessions, want []uint32
	}{
		{[]uint32{1, 3}, []uint32{11, 12, 10}},
		{[]uint32{5}, nil},
		{nil, []uint32{10, 11, 12, 13, 14}},
	}
	for _, test := range tests {
		if got := orderShells(shells, test.sessions); !slices.Equal(got, test.want) {
			t.Errorf("orderShells(%v) = %v, want %v", test.sessions, got, test.want)
		}
	}
}

func TestIsDomainAdministrators(t *testing.T) {
	tests := []struct {
		parts []uint32
		want  bool
	}{
		{[]uint32{21, 1, 2, 3, 512}, true},
		{[]uint32{21, 1, 2, 3, 518}, true},
		{[]uint32{21, 1, 2, 3, 519}, true},
		{[]uint32{21, 1, 2, 3, 520}, true},
		{[]uint32{21, 1, 2, 3, 513}, false},
		{[]uint32{32, 544, 512}, false},
		{[]uint32{21}, false},
		{nil, false},
	}
	for _, test := range tests {
		if got := isDomainAdministrators(test.parts); got != test.want {
			t.Errorf("isDomainAdministrators(%v) = %v", test.parts, got)
		}
	}
}
