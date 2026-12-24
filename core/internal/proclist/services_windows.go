// FenOsa · 2026-12-23 · GPL-3.0

package proclist

import (
	"errors"
	"path/filepath"
	"unsafe"

	"golang.org/x/sys/windows"
	"golang.org/x/sys/windows/registry"
)

const servicesKey = `SYSTEM\CurrentControlSet\Services\`

// hostedServices lists the running services that are libraries inside a shared process.
func hostedServices() []Entry {
	manager, err := windows.OpenSCManager(nil, nil, windows.SC_MANAGER_CONNECT|windows.SC_MANAGER_ENUMERATE_SERVICE)
	if err != nil {
		return nil
	}
	defer windows.CloseServiceHandle(manager)

	var entries []Entry
	for _, service := range activeServices(manager) {
		pid := service.ServiceStatusProcess.ProcessId
		if pid == 0 {
			continue
		}
		library := libraryOf(windows.UTF16PtrToString(service.ServiceName))
		if library == "" {
			continue
		}
		entries = append(entries, Entry{
			PID:     pid,
			Name:    filepath.Base(library),
			Path:    library,
			Service: windows.UTF16PtrToString(service.DisplayName),
		})
	}
	return entries
}

// activeServices asks again with more room until the list fits; it can grow between two calls. The strings of the
// answer lie in the same buffer as the entries.
func activeServices(manager windows.Handle) []windows.ENUM_SERVICE_STATUS_PROCESS {
	buffer := make([]byte, 64<<10)
	for {
		var missing, count uint32
		err := windows.EnumServicesStatusEx(manager, windows.SC_ENUM_PROCESS_INFO, windows.SERVICE_WIN32,
			windows.SERVICE_ACTIVE, &buffer[0], uint32(len(buffer)), &missing, &count, nil, nil)
		if err == nil {
			return unsafe.Slice((*windows.ENUM_SERVICE_STATUS_PROCESS)(unsafe.Pointer(&buffer[0])), count)
		}
		if !errors.Is(err, windows.ERROR_MORE_DATA) || missing == 0 {
			return nil
		}
		buffer = make([]byte, len(buffer)+int(missing))
	}
}

// libraryOf reads the service's ServiceDll. Most services keep it under Parameters, a few next to their other values.
func libraryOf(service string) string {
	for _, key := range []string{servicesKey + service + `\Parameters`, servicesKey + service} {
		if library, found := serviceDLL(key); found {
			return library
		}
	}
	return ""
}

func serviceDLL(path string) (string, bool) {
	key, err := registry.OpenKey(registry.LOCAL_MACHINE, path, registry.QUERY_VALUE)
	if err != nil {
		return "", false
	}
	defer key.Close()
	library, kind, err := key.GetStringValue("ServiceDll")
	if err != nil {
		return "", false
	}
	if kind == registry.EXPAND_SZ {
		if library, err = registry.ExpandString(library); err != nil {
			return "", true
		}
	}
	return library, true
}
