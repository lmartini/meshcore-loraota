# Place beside platformio.ini and run from the MeshCore project root.
# make         : build all environments (PlatformIO handles incremental builds)
# make install : build and copy release files to ../../firmware
# make install-RAK_4631_repeater : build/install just that device
# make clean   : clean these PlatformIO builds; retain installed releases
# Override settings, e.g.: make install INSTALL_DIR=/path/to/firmware

SHELL := /bin/sh
.DEFAULT_GOAL := all

PIO ?= $(HOME)/.venvs/meshcore/bin/pio
INSTALL_DIR ?= ../../firmware
release_number = $(shell awk '$$2 == "MC_$(1)_RELEASE" { gsub(/"/,"",$$3); print $$3; exit }' src/helpers/FirmwareVersions.h)
ifndef COMPANION_VERSION
COMPANION_VERSION := v$(call release_number,LEGACY_COMPANION)
endif
ifndef REPEATER_VERSION
REPEATER_VERSION := v1.19.0-LoraOTA-v$(call release_number,LORAOTA)
endif
PYTHON ?= python3
GH ?= gh
RELEASE_REPO ?= lmartini/meshcore-loraota
RELEASE_DIR ?= $(INSTALL_DIR)/releases
RELEASE_TAG ?=
RELEASE_ITEMS :=

# The pool owns the compiler budget. Serialize orchestration and installs to
# prevent a second, unbounded layer of parallelism from make -j.
export BUILD_CPUS BUILD_WORKERS
.NOTPARALLEL:

.PHONY: all build install clean help
all: build

# Arguments: environment, artifact extension, installed filename stem,
#            optional "bin" to also extract firmware.bin from the DFU ZIP.
# Copy rather than move: preserve PlatformIO artifacts and incremental state.
# Stage each output so failed copying/extraction preserves its previous version.
define FIRMWARE_TARGET
RELEASE_ITEMS += $(1)|$(2)|$(3)|$(4)
.PHONY: $(1) install-$(1) clean-$(1)
build: $(1)
install: install-$(1)
clean: clean-$(1)

$(1):
	$$(if $$(filter $(1),$$(BATCH_ENVS)),,"$$(PIO)" run -e "$(1)" $$(if $$(BUILD_CPUS),-j "$$(BUILD_CPUS)"))
	$(if $(or $(findstring _repeater,$(1)),$(findstring _sensor,$(1))),@$$(if $$(filter $(1),$$(BATCH_ENVS)),:,"$$(PYTHON)" -B tools/check_loraota.py "$(1)" ".pio/build/$(1)/firmware.$(2)"))

install-$(1): $(1)
	@mkdir -p "$$(INSTALL_DIR)"
	@set -eu; \
	trap 'rm -f "$$(INSTALL_DIR)/$(3).$(2).tmp"' EXIT HUP INT TERM; \
	install -m 0644 ".pio/build/$(1)/firmware.$(2)" "$$(INSTALL_DIR)/$(3).$(2).tmp"; \
	mv -f "$$(INSTALL_DIR)/$(3).$(2).tmp" "$$(INSTALL_DIR)/$(3).$(2)"
$(if $(filter bin,$(4)),	@set -eu; \
	trap 'rm -f "$$(INSTALL_DIR)/$(3).bin.tmp"' EXIT HUP INT TERM; \
	unzip -p ".pio/build/$(1)/firmware.zip" firmware.bin > "$$(INSTALL_DIR)/$(3).bin.tmp"; \
	test -s "$$(INSTALL_DIR)/$(3).bin.tmp"; \
	chmod 0644 "$$(INSTALL_DIR)/$(3).bin.tmp"; \
	mv -f "$$(INSTALL_DIR)/$(3).bin.tmp" "$$(INSTALL_DIR)/$(3).bin")
	@printf '%s\n' "Installed $(3).$(2)$(if $(filter bin,$(4)), and $(3).bin) -> $$(INSTALL_DIR)"

clean-$(1):
	"$$(PIO)" run -e "$(1)" -t clean
endef

# Keep the published basenames independent of the PlatformIO environment.
# Select the dedicated receiver versions of the stock XIAO S3 WIO roles.
$(eval $(call FIRMWARE_TARGET,Heltec_E290_companion_ble_wifi_ota,bin,Heltec_E290_companion_ble_wifi_ota_$(COMPANION_VERSION)))
$(eval $(call FIRMWARE_TARGET,heltec_v4_companion_radio_wifi,bin,heltec_v4_companion_radio_wifi_$(COMPANION_VERSION)))
$(eval $(call FIRMWARE_TARGET,Xiao_S3_WIO_repeater_loraota,bin,Xiao_S3_WIO_repeater_$(REPEATER_VERSION)))
$(eval $(call FIRMWARE_TARGET,Xiao_S3_WIO_sensor_loraota,bin,Xiao_S3_WIO_sensor_$(REPEATER_VERSION)))
$(eval $(call FIRMWARE_TARGET,Heltec_E290_2W_companion_ble_wifi_ota,bin,Heltec_E290_2W_companion_ble_wifi_ota_$(COMPANION_VERSION)))
$(eval $(call FIRMWARE_TARGET,Heltec_E290_repeater,bin,Heltec_E290_repeater_$(REPEATER_VERSION)))
$(eval $(call FIRMWARE_TARGET,Heltec_E290_2W_repeater,bin,Heltec_E290_2W_repeater_$(REPEATER_VERSION)))
$(eval $(call FIRMWARE_TARGET,WioTrackerL1Pro_companion_ble_ota,zip,WioTrackerL1Pro_companion_ble_ota_$(COMPANION_VERSION)))
$(eval $(call FIRMWARE_TARGET,RAK_4631_repeater,zip,RAK_4631_repeater-$(REPEATER_VERSION),bin))
$(eval $(call FIRMWARE_TARGET,RAK_3401_repeater,zip,RAK_3401_repeater-$(REPEATER_VERSION),bin))
$(eval $(call FIRMWARE_TARGET,Xiao_nrf52_repeater,zip,Xiao_nrf52_repeater-$(REPEATER_VERSION),bin))
$(eval $(call FIRMWARE_TARGET,RAK_4631_sensor,zip,RAK_4631_sensor-$(REPEATER_VERSION),bin))
$(eval $(call FIRMWARE_TARGET,LilyGo_T-Echo_Card_companion_ble_ota,zip,LilyGo_T-Echo_Card_companion_ble_ota_$(COMPANION_VERSION)))
$(eval $(call FIRMWARE_TARGET,ThinkNode_M1_companion_ble_ota,zip,ThinkNode_M1_companion_ble_ota_$(COMPANION_VERSION)))
$(eval $(call FIRMWARE_TARGET,ProMicro_E22_900M33S_repeater,zip,ProMicro_E22_900M33S_repeater-$(REPEATER_VERSION),bin))
$(eval $(call FIRMWARE_TARGET,SenseCap_Solar_repeater_loraota,zip,SenseCap_Solar_repeater_loraota_$(REPEATER_VERSION),bin))

# Preserve direct build, install and clean commands for existing users.
.PHONY: Xiao_S3_WIO_repeater install-Xiao_S3_WIO_repeater clean-Xiao_S3_WIO_repeater
Xiao_S3_WIO_repeater: Xiao_S3_WIO_repeater_loraota
install-Xiao_S3_WIO_repeater: install-Xiao_S3_WIO_repeater_loraota
clean-Xiao_S3_WIO_repeater: clean-Xiao_S3_WIO_repeater_loraota
.PHONY: Xiao_S3_WIO_sensor install-Xiao_S3_WIO_sensor clean-Xiao_S3_WIO_sensor
Xiao_S3_WIO_sensor: Xiao_S3_WIO_sensor_loraota
install-Xiao_S3_WIO_sensor: install-Xiao_S3_WIO_sensor_loraota
clean-Xiao_S3_WIO_sensor: clean-Xiao_S3_WIO_sensor_loraota

# HSM builds use the same version strings for filenames and device reports.
HSM_REPEATER_VERSION := v1.19.0-HSMv1-v$(call release_number,HSM_REPEATER)
HSM_COMPANION_VERSION := v1.19.0-hsm-v$(call release_number,HSM_COMPANION)
ifneq ($(words $(foreach key,HSM_REPEATER HSM_COMPANION LORAOTA LEGACY_COMPANION,$(call release_number,$(key)))),4)
$(error Missing release number in src/helpers/FirmwareVersions.h)
endif

# Consume the exact same environment list as PlatformIO. Only OTA-capable
# nRF52 images get an additional raw BIN. Keep stock firmware recipes intact.
HSM_PROFILE ?= all
ifneq ($(HSM_PROFILE),all)
ifneq ($(HSM_PROFILE),core)
$(error HSM_PROFILE must be all or core)
endif
endif
hsm_targets = $(shell awk '/^\[env:/ { name=substr($$0,6,length($$0)-6) } \
  /^custom_hsm_package/ { pkg=$$3 } \
  /^custom_hsm_group/ && pkg=="$(1)" && ("$(2)"=="all" || $$3=="$(2)") {print name}' hsm/targets.ini)
HSM_REPEATER_DFU := $(call hsm_targets,dfu,$(HSM_PROFILE))
HSM_REPEATER_BIN := $(call hsm_targets,bin,$(HSM_PROFILE))
HSM_REPEATER_ZIP := $(call hsm_targets,zip,$(HSM_PROFILE))
HSM_REPEATERS := $(HSM_REPEATER_DFU) $(HSM_REPEATER_BIN) $(HSM_REPEATER_ZIP)
ifeq ($(filter Xiao_nrf52_hsm_repeater,$(HSM_REPEATER_DFU)),)
$(error Missing HSM repeater configuration)
endif
HSM_COMPANION_BIN := Heltec_E290_hsm_companion_ble_wifi_ota \
  heltec_v4_hsm_companion_radio_wifi \
  Heltec_E290_2W_hsm_companion_ble_wifi_ota
HSM_COMPANION_ZIP := WioTrackerL1Pro_hsm_companion_ble_ota \
  LilyGo_T-Echo_Card_hsm_companion_ble_ota \
  ThinkNode_M1_hsm_companion_ble_ota
HSM_COMPANIONS := $(HSM_COMPANION_BIN) $(HSM_COMPANION_ZIP)
HSM_ENVS := $(HSM_REPEATERS) $(HSM_COMPANIONS)

# Register the same receiver-capable parents for direct builds and releases.
# Keep pre-existing names and filenames (including the two WIO aliases).
legacy_parents = $(shell awk '/^custom_hsm_package/ { pkg=$$3 } \
  /^custom_hsm_group/ { group=$$3 } \
  /^custom_loraota_parent/ && pkg=="$(1)" && ("$(HSM_PROFILE)"=="all" || group=="$(HSM_PROFILE)") {print $$3}' hsm/targets.ini)
EXISTING_ENVS := $(foreach spec,$(RELEASE_ITEMS),$(firstword $(subst |, ,$(spec))))
$(foreach e,$(filter-out $(EXISTING_ENVS),$(call legacy_parents,bin)),$(eval $(call FIRMWARE_TARGET,$(e),bin,$(e)_$(REPEATER_VERSION))))
$(foreach e,$(filter-out $(EXISTING_ENVS),$(call legacy_parents,dfu)),$(eval $(call FIRMWARE_TARGET,$(e),zip,$(e)-$(REPEATER_VERSION),bin)))
LEGACY_RECEIVERS := $(foreach spec,$(RELEASE_ITEMS),$(if $(or $(findstring _repeater,$(spec)),$(findstring _sensor,$(spec))),$(spec)))

$(foreach e,$(HSM_REPEATER_BIN),$(eval $(call FIRMWARE_TARGET,$(e),bin,$(e)_$(HSM_REPEATER_VERSION))))
$(foreach e,$(HSM_REPEATER_DFU),$(eval $(call FIRMWARE_TARGET,$(e),zip,$(e)-$(HSM_REPEATER_VERSION),bin)))
$(foreach e,$(HSM_REPEATER_ZIP),$(eval $(call FIRMWARE_TARGET,$(e),zip,$(e)-$(HSM_REPEATER_VERSION))))
$(foreach e,$(HSM_COMPANION_BIN),$(eval $(call FIRMWARE_TARGET,$(e),bin,$(e)_$(HSM_COMPANION_VERSION))))
$(foreach e,$(HSM_COMPANION_ZIP),$(eval $(call FIRMWARE_TARGET,$(e),zip,$(e)_$(HSM_COMPANION_VERSION))))

HSM_ITEMS := $(filter $(addsuffix |%,$(HSM_ENVS)),$(RELEASE_ITEMS))
HSM_COMPANION_ITEMS := $(filter $(addsuffix |%,$(HSM_COMPANIONS)),$(HSM_ITEMS))
COMBINED_ITEMS := $(strip $(HSM_ITEMS) $(LEGACY_RECEIVERS))
# Ordinary builds share the release scheduler. Keep single-board commands,
# aliases and all existing install recipes. Never prebuild across a clean.
GOALS := $(if $(MAKECMDGOALS),$(MAKECMDGOALS),all)
ALL_ENVS := $(foreach spec,$(RELEASE_ITEMS),$(firstword $(subst |, ,$(spec))))
REQUESTED := $(filter $(ALL_ENVS),$(patsubst install-%,%,$(GOALS))) \
  $(if $(filter all build install,$(GOALS)),$(ALL_ENVS)) \
  $(if $(filter hsm install-hsm,$(GOALS)),$(HSM_ENVS)) \
  $(if $(filter hsm-repeater,$(GOALS)),$(HSM_REPEATERS)) \
  $(if $(filter hsm-companion,$(GOALS)),$(HSM_COMPANIONS))
BATCH_ENVS := $(if $(filter clean% release-%,$(GOALS)),,$(if $(word 2,$(sort $(REQUESTED))),$(sort $(REQUESTED))))
ifneq ($(strip $(BATCH_ENVS)),)
.PHONY: firmware-batch
$(BATCH_ENVS): | firmware-batch
firmware-batch:
	@"$(PYTHON)" -B tools/firmware_build.py --pio "$(PIO)" $(foreach item,$(filter $(addsuffix |%,$(BATCH_ENVS)),$(RELEASE_ITEMS)),'$(item)')
endif

.PHONY: release-list-combined release-build-combined
release-list-combined:
	@printf '%s\n' $(foreach item,$(COMBINED_ITEMS),'$(item)')

.PHONY: check-loraota
check-loraota:
	@"$(PYTHON)" -B tools/check_loraota.py --pio "$(PIO)" --audit $(foreach item,$(RELEASE_ITEMS),'$(firstword $(subst |, ,$(item)))')

.PHONY: hsm-list
hsm-list:
	@printf '%s\n' $(foreach item,$(HSM_ITEMS),'$(item)')

.PHONY: hsm hsm-repeater hsm-companion install-hsm clean-hsm
hsm: hsm-repeater hsm-companion
hsm-repeater: $(HSM_REPEATERS)
hsm-companion: $(HSM_COMPANIONS)
install-hsm: $(addprefix install-,$(HSM_ENVS))
clean-hsm: $(addprefix clean-,$(HSM_ENVS))

help:
	@printf '%s\n' \
	  'make                  Build all $(words $(RELEASE_ITEMS)) environments' \
	  'make hsm              Build HSM repeater and companion images' \
	  'make check-loraota    Audit receiver selection using resolved PlatformIO settings' \
	  'make hsm-list         List HSM environments and firmware filenames' \
	  'make hsm HSM_PROFILE=core  Build primary repeaters and all HSM companions' \
	  'make hsm-repeater     Build HSM repeaters only' \
	  'make hsm-companion    Build HSM management companions only' \
	  'make install-hsm      Build and install HSM images only' \
	  'make clean-hsm        Clean just the HSM builds' \
	  'make install          Build and install all release files' \
	  'make <environment>    Build one environment' \
	  'make install-<environment>  Build and install one environment' \
	  'make clean            Clean builds, retaining installed releases' \
	  'make clean-<environment>    Clean one environment' \
	  'BUILD_CPUS=32 BUILD_WORKERS=4  Four parallel builds, eight jobs each' \
	  'Settings: PIO, INSTALL_DIR, COMPANION_VERSION, REPEATER_VERSION' \
	  'Default install directory: ../../firmware' \
	  'make release-build RELEASE_TAG=TAG     Clean-build and stage selected images' \
	  'make release-build-companion RELEASE_TAG=TAG  Stage companion images only' \
	  'make release-build-hsm-companion RELEASE_TAG=TAG  Stage only HSM companions' \
	  'make release-list-combined             List HSM and legacy receivers' \
	  'make release-build-combined RELEASE_TAG=TAG  Stage HSM and legacy receivers' \
	  'make release-build-hsm RELEASE_TAG=TAG  Stage HSM images only' \
	  'make release-publish RELEASE_TAG=TAG   Upload staged images and publish release' \
	  'Release directory: $(RELEASE_DIR)/TAG; repository: $(RELEASE_REPO)' \
	  'See docs/firmware-releases.md before publishing'

# Deliberately separate: normal builds/installs never publish to GitHub.
.PHONY: release-build release-build-companion release-build-hsm release-publish
# Fail closed by default. Opt in to reporting unavailable extended boards.
ifeq ($(HSM_ALLOW_PARTIAL),1)
HSM_EXTRA := $(foreach kind,dfu zip bin,$(call hsm_targets,$(kind),extra))
release-build-hsm release-build-combined: OPTIONAL_ITEMS := $(filter $(HSM_ENVS),$(HSM_EXTRA))
endif
release-build-combined: RELEASE_ITEMS := $(COMBINED_ITEMS)
release-build-combined: release-build
release-build-hsm: RELEASE_ITEMS := $(HSM_ITEMS)
release-build-hsm: release-build
.PHONY: release-build-hsm-companion
release-build-hsm-companion: RELEASE_ITEMS := $(HSM_COMPANION_ITEMS)
release-build-hsm-companion: release-build

# Reuse the full release pipeline, selecting only companion environments.
release-build-companion: RELEASE_ITEMS := $(foreach item,$(RELEASE_ITEMS),$(if $(findstring _companion_,$(firstword $(subst |, ,$(item)))),$(item)))
release-build-companion: release-build

release-build:
	"$(PYTHON)" tools/firmware_release.py build --tag "$(RELEASE_TAG)" --repo "$(RELEASE_REPO)" --directory "$(RELEASE_DIR)" --pio "$(PIO)" $(if $(RELEASE_GUIDE),--guide "$(RELEASE_GUIDE)") $(foreach item,$(RELEASE_ITEMS),--item '$(item)') $(foreach env,$(OPTIONAL_ITEMS),--optional-hsm '$(env)')

release-publish:
	"$(PYTHON)" tools/firmware_release.py publish --tag "$(RELEASE_TAG)" --repo "$(RELEASE_REPO)" --directory "$(RELEASE_DIR)" --gh "$(GH)"
