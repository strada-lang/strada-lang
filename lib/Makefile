# Makefile for building Strada libraries in lib/
#
# Usage:
#   make        # build configured core libraries (via top-level Makefile)
#   make perl5  # build Perl 5 integration C library (requires libperl-dev)
#   make usb    # build USB C library (requires libusb-1.0-0-dev)
#   make clean  # clean built library artifacts

SUBDIRS = Digest perl5 usb readline tcc
STRADA = ../strada

# One job per core, unless make is given -j itself (see the top Makefile)
BUILD_JOBS ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)
ifeq ($(MAKELEVEL),0)
MAKEFLAGS += -j$(BUILD_JOBS)
endif
ifneq ($(filter clean rebuild,$(MAKECMDGOALS)),)
.NOTPARALLEL:
endif

.PHONY: all clean $(SUBDIRS)

all:
	$(MAKE) -C .. libs

$(SUBDIRS):
	$(MAKE) -C $@

clean:
	@for dir in $(SUBDIRS); do \
		$(MAKE) -C $$dir clean; \
	done
	@rm -f *.so *.o
