# SPDX-License-Identifier: GPL-3.0-or-later
# Sidecar's web page: upstream's web-next (../upstream/web-next, with ../upstream/patches/web-next-expander.patch) and the
# port's part (src/), which stands in it as src/expander.
#   make              typecheck, build, and pack build/sidecar-web.zip, the mod's WEB bundle
#   make test         upstream's unit tests and this part's (test/)
#   make serve        the same to look at by hand
#   make browser      the bundle in a browser against the runtime's host build (test/browser.mjs)
# The same sources always give the same bundle: both elemods name it by its hash (port plan D7). Needs Node 20 and Python 3.
.PHONY: all test tree library browser serve clean
UP := ../upstream
W := build/web-next
RT ?= ../../../expander-runtime
export WEB_COMMIT := $(shell git log -1 --abbrev=7 --format=%h -- src $(UP)/web-next $(UP)/web $(UP)/VERSION)
export WEB_DIRTY := $(if $(shell git status --porcelain -- src $(UP)/web-next $(UP)/web $(UP)/VERSION),1,0)

all: build/sidecar-web.zip

# build/ is laid out as sidecar-firmware is, because upstream's page reads ../VERSION and ../web/lfo.js
tree:
	@mkdir -p $(W) build/web
	@cp $(UP)/VERSION build/ && cp $(UP)/web/lfo.js build/web/
	@rm -rf $(W)/src $(W)/dist
	@cp -R $(UP)/web-next/. $(W)/
	@mkdir -p $(W)/src/expander && cp src/* test/*.test.ts $(W)/src/expander/
	@cmp -s $(W)/package-lock.json build/installed || { (cd $(W) && npm ci --no-audit --no-fund --silent) && cp $(W)/package-lock.json build/installed; }

build/sidecar-web.zip: tree
	cd $(W) && npm run --silent build
	python3 pack.py $(W)/dist $@

test: tree
	cd $(W) && npx vitest run

# a control service on ../services/common/web.h, for this machine (test/serve.py)
build/t_display.exb: test/t_display.cpp ../services/common/web.h ../services/common/requests.h
	$(MAKE) -s -C ../services build/rt/stamp EXPANDER_RUNTIME=$(abspath $(RT))
	$(CXX) -O2 -fPIC -Wall -Wextra -Werror -Wno-missing-field-initializers -fvisibility=hidden -fno-plt -fno-asynchronous-unwind-tables -fno-stack-protector \
	  -U_FORTIFY_SOURCE -std=c++20 -fno-exceptions -fno-rtti -fno-threadsafe-statics -I../services/build/rt/blob -shared -nostdlib \
	  -Wl,-Bsymbolic,-z,norelro,--build-id=none,-T,../services/build/rt/blob/exb.ld -o build/t_display.elf $<
	python3 ../services/build/rt/tools/exbpack.py build/t_display.elf $@

# the real ones
LIBRARY := ../services/build/host/library.exb ../services/build/host/recorder.exb
library:
	$(MAKE) -s -C ../services $(foreach s,library recorder juno modulation play,build/host/$(s).exb) EXPANDER_RUNTIME=$(abspath $(RT))

browser: build/sidecar-web.zip build/t_display.exb library
	node test/browser.mjs $(RT) build/sidecar-web.zip build/t_display.exb $(LIBRARY)

# the same to look at: http://127.0.0.1:8100/, a pairing code from http://127.0.0.1:8101/code
serve: build/sidecar-web.zip build/t_display.exb library
	python3 test/serve.py $(RT) build/sidecar-web.zip build/t_display.exb $(LIBRARY)

clean:
	rm -rf build
