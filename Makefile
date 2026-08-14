PIO ?= pio
ENV ?= qspi_nv3041a
UPLOAD_PORT ?=
MONITOR_PORT ?=

UPLOAD_FLAGS :=
ifneq ($(strip $(UPLOAD_PORT)),)
UPLOAD_FLAGS += --upload-port $(UPLOAD_PORT)
endif

MONITOR_FLAGS :=
ifneq ($(strip $(MONITOR_PORT)),)
MONITOR_FLAGS += --monitor-port $(MONITOR_PORT)
endif

.PHONY: build flash upload monitor test clean

build:
	$(PIO) run -e $(ENV)

flash: upload

upload:
	$(PIO) run -e $(ENV) -t upload $(UPLOAD_FLAGS)

monitor:
	$(PIO) run -e $(ENV) -t monitor $(MONITOR_FLAGS)

test:
	$(PIO) test -e native

clean:
	$(PIO) run -t clean

# Examples:
#   make build
#   make upload UPLOAD_PORT=/dev/ttyUSB0
#   make monitor MONITOR_PORT=/dev/ttyUSB0
#   make test
