// FenOsa · 2026-12-23 · GPL-3.0

//go:build !unix

package guard

// Windows knows the core by its program file.

func IdentityEnabled() bool { return false }

func ApplyIdentity() error { return nil }
