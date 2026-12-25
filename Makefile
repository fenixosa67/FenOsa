# Builds Feno against the Qt 6 of this system: make, then sudo make install.
# docs/dev/TESTING.md lists what it needs.

PREFIX ?= /usr/local
JOBS ?= $(shell nproc 2>/dev/null || echo 2)
# RULESETS=0 leaves out the rule-sets of the route presets and the address lists of Xray, which Feno then downloads on first use.
RULESETS ?= 1
CMAKE_FLAGS ?=

BUILD := $(CURDIR)/build
LIBDIR := $(PREFIX)/lib/fenosa
SRSLIST_URL := https://raw.githubusercontent.com/throneproj/routeprofiles/rule-set/srslist.h

# Distributions set GOTOOLCHAIN=local; auto lets an older go download the version core/go.mod asks for.
export GOTOOLCHAIN ?= auto

.PHONY: all check gui core install uninstall clean

all: gui core $(if $(filter 1,$(RULESETS)),$(BUILD)/rule-sets)

check:
	@[ "$$(uname -s)" = Linux ] || { echo "This Makefile builds Feno for Linux" >&2; exit 1; }
	@for tool in cmake go protoc curl; do \
		command -v $$tool >/dev/null || { echo "$$tool not found: see docs/dev/TESTING.md for the build requirements" >&2; exit 1; }; \
	done
	@v=$$(GOTOOLCHAIN=local go env GOVERSION | sed 's/^go//'); \
	[ "$$(printf '%s\n' 1.21 "$$v" | sort -V | head -n1)" = 1.21 ] || { echo "Go $$v is too old: Go 1.21 or newer is needed" >&2; exit 1; }

gui: check $(BUILD)/srslist.h
	cmake -S . -B "$(BUILD)" -DCMAKE_BUILD_TYPE=Release -DNKR_PACKAGE=ON -DINPUT_VERSION="$$(sed -n 's/^#### *//p' CHANGELOG.md | head -n1 | tr -d '\r ')" $(CMAKE_FLAGS)
	cmake --build "$(BUILD)" --parallel $(JOBS)

# script/build_go.sh is the release builds' recipe. CRONET_PUREGO loads NaiveProxy's libcronet.so from next to the core.
core: check
	cd core && GOBIN="$(BUILD)/gobin" go install google.golang.org/protobuf/cmd/protoc-gen-go && \
		GOBIN="$(BUILD)/gobin" GOTOOLCHAIN=$$(go env GOVERSION) go install google.golang.org/grpc/cmd/protoc-gen-go-grpc@v1.6.2
	PATH="$(BUILD)/gobin:$$PATH" GOOS=linux GOARCH=$$(go env GOARCH) DEST="$(BUILD)/core" CRONET_PUREGO=1 \
		bash script/build_go.sh

$(BUILD)/srslist.h:
	mkdir -p "$(BUILD)"
	curl -fLsS --retry 3 -o "$@.tmp" "$(SRSLIST_URL)"
	mv "$@.tmp" "$@"

$(BUILD)/rule-sets: | $(BUILD)/srslist.h
	rm -rf "$@.tmp"
	bash script/fetch_rulesets.sh "$@.tmp" "$(BUILD)/srslist.h"
	mv "$@.tmp" "$@"

install:
	@[ -x "$(BUILD)/Feno" ] && [ -x "$(BUILD)/core/FenoCore" ] || { echo "Nothing to install: run make first" >&2; exit 1; }
	install -Dm755 "$(BUILD)/Feno" "$(DESTDIR)$(LIBDIR)/Feno"
	install -Dm755 "$(BUILD)/core/FenoCore" "$(DESTDIR)$(LIBDIR)/FenoCore"
	install -Dm644 "$(BUILD)/core/libcronet.so" "$(DESTDIR)$(LIBDIR)/libcronet.so"
	[ ! -d "$(BUILD)/rule-sets" ] || install -Dm644 -t "$(DESTDIR)$(LIBDIR)/rule-sets" "$(BUILD)"/rule-sets/*.srs "$(BUILD)"/rule-sets/*.dat
	install -d "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(PREFIX)/share/applications"
	ln -sf "$(LIBDIR)/Feno" "$(DESTDIR)$(PREFIX)/bin/fenosa"
	install -Dm644 res/public/FenOsa.png "$(DESTDIR)$(PREFIX)/share/icons/hicolor/512x512/apps/fenosa.png"
	printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Feno' \
		'Comment=Qt based cross-platform GUI proxy configuration manager (backend: sing-box)' \
		'Exec=$(LIBDIR)/Feno' 'Icon=fenosa' 'Terminal=false' 'Categories=Network;' 'StartupWMClass=FenOsa' \
		>"$(DESTDIR)$(PREFIX)/share/applications/Feno.desktop"

uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/fenosa" "$(DESTDIR)$(PREFIX)/share/applications/Feno.desktop" \
		"$(DESTDIR)$(PREFIX)/share/icons/hicolor/512x512/apps/fenosa.png"
	rm -rf "$(DESTDIR)$(LIBDIR)"

clean:
	rm -rf "$(BUILD)"
