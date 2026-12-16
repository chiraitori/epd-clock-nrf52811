import os, subprocess, concurrent.futures

SDK = os.environ.get("NRF5_SDK", r"d:\trigger\nRF5_SDK_17.1.1")
FW  = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(FW, "build")
os.makedirs(OUT, exist_ok=True)

SRCS = [
    f"{SDK}/modules/nrfx/mdk/gcc_startup_nrf52811.S",
    f"{SDK}/modules/nrfx/mdk/system_nrf52811.c",
    f"{SDK}/components/libraries/util/app_error.c",
    f"{SDK}/components/libraries/util/app_error_handler_gcc.c",
    f"{SDK}/components/libraries/util/app_error_weak.c",
    f"{SDK}/components/libraries/util/app_util_platform.c",
    f"{SDK}/components/libraries/util/nrf_assert.c",
    f"{SDK}/components/libraries/atomic/nrf_atomic.c",
    f"{SDK}/components/libraries/atomic_fifo/nrf_atfifo.c",
    f"{SDK}/components/libraries/atomic_flags/nrf_atflags.c",
    f"{SDK}/modules/nrfx/soc/nrfx_atomic.c",
    f"{SDK}/components/libraries/balloc/nrf_balloc.c",
    f"{SDK}/components/libraries/memobj/nrf_memobj.c",
    f"{SDK}/components/libraries/experimental_section_vars/nrf_section_iter.c",
    f"{SDK}/components/libraries/sortlist/nrf_sortlist.c",
    f"{SDK}/components/libraries/strerror/nrf_strerror.c",
    f"{SDK}/components/libraries/timer/app_timer2.c",
    f"{SDK}/components/libraries/timer/drv_rtc.c",
    f"{SDK}/components/libraries/pwr_mgmt/nrf_pwr_mgmt.c",
    f"{SDK}/components/libraries/log/src/nrf_log_frontend.c",
    f"{SDK}/components/libraries/log/src/nrf_log_str_formatter.c",
    f"{SDK}/external/fprintf/nrf_fprintf.c",
    f"{SDK}/external/fprintf/nrf_fprintf_format.c",
    f"{SDK}/components/ble/common/ble_advdata.c",
    f"{SDK}/components/ble/common/ble_conn_params.c",
    f"{SDK}/components/ble/common/ble_conn_state.c",
    f"{SDK}/components/ble/common/ble_srv_common.c",
    f"{SDK}/components/ble/nrf_ble_gatt/nrf_ble_gatt.c",
    f"{SDK}/components/softdevice/common/nrf_sdh.c",
    f"{SDK}/components/softdevice/common/nrf_sdh_ble.c",
    f"{SDK}/components/softdevice/common/nrf_sdh_soc.c",
    f"{FW}/main.c",
    f"{FW}/epd_nrf.c",
    f"{FW}/clock_ui.c",
]

INCS = [
    f"{FW}/config",
    f"{FW}",
    f"{SDK}/components/softdevice/s112/headers",
    f"{SDK}/components/softdevice/s112/headers/nrf52",
    f"{SDK}/components/softdevice/common",
    f"{SDK}/components/toolchain/cmsis/include",
    f"{SDK}/modules/nrfx",
    f"{SDK}/modules/nrfx/hal",
    f"{SDK}/modules/nrfx/mdk",
    f"{SDK}/modules/nrfx/drivers/include",
    f"{SDK}/integration/nrfx",
    f"{SDK}/components/libraries/util",
    f"{SDK}/components/libraries/timer",
    f"{SDK}/components/libraries/pwr_mgmt",
    f"{SDK}/components/libraries/atomic",
    f"{SDK}/components/libraries/atomic_fifo",
    f"{SDK}/components/libraries/atomic_flags",
    f"{SDK}/components/libraries/balloc",
    f"{SDK}/components/libraries/memobj",
    f"{SDK}/components/libraries/experimental_section_vars",
    f"{SDK}/components/libraries/sortlist",
    f"{SDK}/components/libraries/strerror",
    f"{SDK}/components/libraries/mutex",
    f"{SDK}/components/libraries/log",
    f"{SDK}/components/libraries/log/src",
    f"{SDK}/components/libraries/delay",
    f"{SDK}/external/fprintf",
    f"{SDK}/components/ble/common",
    f"{SDK}/components/ble/nrf_ble_gatt",
    f"{SDK}/components/boards",
]

CFLAGS = [
    "-mcpu=cortex-m4", "-mthumb", "-mabi=aapcs", "-mfloat-abi=soft",
    "-Os", "-ffunction-sections", "-fdata-sections", "-fno-strict-aliasing",
    "-fno-builtin", "-fshort-enums",
    "-DAPP_TIMER_V2", "-DAPP_TIMER_V2_RTC1_ENABLED",
    "-DCONFIG_GPIO_AS_PINRESET", "-DFLOAT_ABI_SOFT",
    "-DNRF52811_XXAA", "-DNRF_SD_BLE_API_VERSION=7",
    "-DS112", "-DSOFTDEVICE_PRESENT",
    "-D__STACK_SIZE=2048", "-D__HEAP_SIZE=0",
] + [f"-I{d}" for d in INCS]

def compile_one(src):
    obj = os.path.join(OUT, os.path.basename(src) + ".o")
    cmd = ["arm-none-eabi-gcc", "-c"] + CFLAGS + [src, "-o", obj]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"Compile failed {src}:\n{r.stderr}")
    return obj

with concurrent.futures.ThreadPoolExecutor() as ex:
    objs = list(ex.map(compile_one, SRCS))

elf = os.path.join(OUT, "epd_clock.elf")
binf = os.path.join(OUT, "epd_clock.bin")
ld = os.path.join(FW, "nrf52811_s112.ld")
lcmd = [
    "arm-none-eabi-gcc", "-mcpu=cortex-m4", "-mthumb", "-mabi=aapcs", "-mfloat-abi=soft",
    f"-T{ld}", f"-L{SDK}/modules/nrfx/mdk",
    "-Wl,--gc-sections", "--specs=nano.specs", "-lc", "-lnosys", "-lm",
] + objs + ["-o", elf]

r = subprocess.run(lcmd, capture_output=True, text=True)
if r.returncode != 0:
    raise RuntimeError(f"Link failed:\n{r.stderr}")

subprocess.check_call(["arm-none-eabi-objcopy", "-O", "binary", elf, binf])
subprocess.check_call(["arm-none-eabi-size", elf])
print("BUILT:", binf, os.path.getsize(binf), "bytes")
