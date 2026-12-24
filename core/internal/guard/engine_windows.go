// FenOsa · 2026-12-23 · GPL-3.0

package guard

import (
	"encoding/binary"
	"fmt"
	"log"
	"net/netip"
	"runtime"
	"unsafe"

	"golang.org/x/sys/windows"
)

const transactionWait = 10_000 // milliseconds

// Windows reports these when its filtering service is not running.
const (
	errServerUnavailable     = windows.Errno(1722)
	errEndpointNotRegistered = windows.Errno(1753)
)

// engine is a session with the filtering service of Windows. The service removes everything that was added through it
// as soon as it ends, however it ends.
type engine struct {
	handle   uintptr
	provider windows.GUID
	sublayer windows.GUID
}

func openEngine() (*engine, error) {
	session := fwpmSession0{
		displayData:          label("FenOsa kill switch"),
		flags:                fwpmSessionFlagDynamic,
		txnWaitTimeoutInMSec: transactionWait,
	}
	opened := &engine{}
	if err := fwpmEngineOpen0(&session, &opened.handle); err != nil {
		return nil, explainOpen(err)
	}
	return opened, nil
}

func explainOpen(err error) error {
	switch err {
	case windows.ERROR_ACCESS_DENIED:
		return fail(codePrivilege, "the filtering engine refused access: %v", err)
	case errServerUnavailable, errEndpointNotRegistered:
		return fail(codeUnsupported, "the Base Filtering Engine (BFE) service is not running: %v", err)
	}
	return fmt.Errorf("open the filtering engine: %w", err)
}

func (e *engine) close() {
	if err := fwpmEngineClose0(e.handle); err != nil {
		log.Printf("guard: close the filtering engine: %v", err)
	}
}

// atomically makes all changes of a function count at once, or none of them.
func (e *engine) atomically(change func() error) error {
	if err := fwpmTransactionBegin0(e.handle); err != nil {
		return fmt.Errorf("begin transaction: %w", err)
	}
	if err := change(); err != nil {
		_ = fwpmTransactionAbort0(e.handle)
		return err
	}
	if err := fwpmTransactionCommit0(e.handle); err != nil {
		_ = fwpmTransactionAbort0(e.handle)
		return fmt.Errorf("commit transaction: %w", err)
	}
	return nil
}

// addSublayer makes the place for our filters. It has the highest weight, so no other program's filters come before.
func (e *engine) addSublayer() (err error) {
	if e.provider, err = windows.GenerateGUID(); err != nil {
		return err
	}
	if e.sublayer, err = windows.GenerateGUID(); err != nil {
		return err
	}
	provider := fwpmProvider0{providerKey: e.provider, displayData: label("FenOsa")}
	if err = fwpmProviderAdd0(e.handle, &provider); err != nil {
		return fmt.Errorf("add provider: %w", err)
	}
	sublayer := fwpmSublayer0{
		subLayerKey: e.sublayer,
		displayData: label("FenOsa kill switch"),
		providerKey: &e.provider,
		weight:      0xFFFF,
	}
	if err = fwpmSubLayerAdd0(e.handle, &sublayer); err != nil {
		return fmt.Errorf("add sublayer: %w", err)
	}
	return nil
}

// add makes one filter of each rule for each of its layers and returns their numbers.
func (e *engine) add(rules []rule) ([]uint64, error) {
	var pin runtime.Pinner
	defer pin.Unpin()
	var ids []uint64
	for _, rule := range rules {
		for _, layer := range rule.layers {
			filter := e.filter(rule, layer, &pin)
			var id uint64
			if err := fwpmFilterAdd0(e.handle, filter, &id); err != nil {
				return nil, fmt.Errorf("add filter %q: %w", rule.name, err)
			}
			ids = append(ids, id)
		}
	}
	return ids, nil
}

func (e *engine) filter(rule rule, layer windows.GUID, pin *runtime.Pinner) *fwpmFilter0 {
	filter := &fwpmFilter0{
		displayData: label("FenOsa: " + rule.name),
		providerKey: &e.provider,
		layerKey:    layer,
		subLayerKey: e.sublayer,
		weight:      fwpValue0{typ: fwpUint8, value: uintptr(rule.weight)},
		action:      fwpmAction0{typ: fwpActionPermit},
	}
	if rule.block {
		filter.action.typ = fwpActionBlock
	}
	if len(rule.when) > 0 {
		conditions := make([]fwpmFilterCondition0, len(rule.when))
		for i, condition := range rule.when {
			conditions[i] = condition.forWindows(pin)
		}
		filter.filterCondition = &conditions[0]
		filter.numFilterConditions = uint32(len(conditions))
	}
	return filter
}

func (e *engine) remove(ids []uint64) error {
	for _, id := range ids {
		if err := fwpmFilterDeleteById0(e.handle, id); err != nil {
			return fmt.Errorf("delete filter %d: %w", id, err)
		}
	}
	return nil
}

// holds fails when one of the filters is gone.
func (e *engine) holds(ids []uint64) error {
	for _, id := range ids {
		var filter *fwpmFilter0
		if err := fwpmFilterGetById0(e.handle, id, &filter); err != nil {
			return fmt.Errorf("look up block filter %d: %w", id, err)
		}
		fwpmFreeMemory0(unsafe.Pointer(&filter))
	}
	return nil
}

// forWindows writes a condition in the form of the filtering service: numbers up to 32 bits by value, anything larger as
// an address.
func (c condition) forWindows(pin *runtime.Pinner) fwpmFilterCondition0 {
	match := uint32(fwpMatchEqual)
	if c.value == any(loopback{}) {
		match = fwpMatchFlagsAllSet
	}
	return fwpmFilterCondition0{fieldKey: c.field, matchType: match, conditionValue: rawValue(c.value, pin)}
}

func rawValue(value any, pin *runtime.Pinner) fwpValue0 {
	switch value := value.(type) {
	case uint8:
		return fwpValue0{fwpUint8, uintptr(value)}
	case uint16:
		return fwpValue0{fwpUint16, uintptr(value)}
	case uint32:
		return fwpValue0{fwpUint32, uintptr(value)}
	case uint64:
		return fwpValue0{fwpUint64, held(pin, value)}
	case netip.Addr:
		return fwpValue0{fwpByteArray16Type, held(pin, value.As16())}
	case netip.Prefix:
		return prefixValue(value.Masked(), pin)
	case *fwpByteBlob:
		return fwpValue0{fwpByteBlobType, uintptr(unsafe.Pointer(value))} // memory of Windows, it does not move
	case loopback:
		return fwpValue0{fwpUint32, fwpConditionFlagIsLoopback}
	}
	panic(fmt.Sprintf("no filter value for a %T", value))
}

func prefixValue(prefix netip.Prefix, pin *runtime.Pinner) fwpValue0 {
	if !prefix.Addr().Is4() {
		return fwpValue0{fwpV6AddrMask, held(pin, fwpV6AddrAndMask{prefix.Addr().As16(), uint8(prefix.Bits())})}
	}
	address := prefix.Addr().As4()
	return fwpValue0{fwpV4AddrMask, held(pin, fwpV4AddrAndMask{
		addr: binary.BigEndian.Uint32(address[:]),
		mask: ^uint32(0) << (32 - prefix.Bits()),
	})}
}

// held returns the address of a value that stays where it is until pin lets go. Go does not see an address in a uintptr,
// it would free or move the value.
func held[T any](pin *runtime.Pinner, value T) uintptr {
	pin.Pin(&value)
	return uintptr(unsafe.Pointer(&value))
}

func label(text string) fwpmDisplayData0 {
	name, _ := windows.UTF16PtrFromString(text)
	return fwpmDisplayData0{name: name}
}
