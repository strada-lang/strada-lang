# Makefile for Strada tools
#
# Usage:
#   make              - Build all tools
#   make strada-soinfo - Build strada-soinfo tool
#   make clean        - Remove built tools

STRADA = ../strada

# One job per core, unless make is given -j itself (see the top Makefile)
BUILD_JOBS ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)
ifeq ($(MAKELEVEL),0)
MAKEFLAGS += -j$(BUILD_JOBS)
endif
ifneq ($(filter clean rebuild,$(MAKECMDGOALS)),)
.NOTPARALLEL:
endif

# All tools to build
TOOLS = strada-soinfo strada-md2html strada-md2man stradadoc

.PHONY: all clean $(TOOLS)

all: $(TOOLS)

strada-soinfo: strada-soinfo.strada
	$(STRADA) strada-soinfo.strada
	@echo "Built: strada-soinfo"

strada-md2html: strada-md2html.strada
	$(STRADA) strada-md2html.strada
	@echo "Built: strada-md2html"

strada-md2man: strada-md2man.strada
	$(STRADA) strada-md2man.strada
	@echo "Built: strada-md2man"

stradadoc: stradadoc.strada
	$(STRADA) stradadoc.strada
	@echo "Built: stradadoc"

clean:
	rm -f $(TOOLS) $(addsuffix .o,$(TOOLS)) $(addsuffix .c,$(TOOLS))
	@echo "Cleaned tools directory"
