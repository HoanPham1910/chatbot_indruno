# extra_scripts/flash_model.py
Import("env")
import os
import sys
import subprocess

COMPONENT_PATH = os.path.join(os.getcwd(), "components", "esp-sr")
MODEL_SCRIPT   = os.path.join(COMPONENT_PATH, "model", "movemodel.py")
OFFSET = hex(0xA10000)

def flash_model(source, target, env):
    pioenv    = env["PIOENV"]
    build_dir = os.path.join(os.getcwd(), ".pio", "build", pioenv)
    sdkconfig = os.path.join(os.getcwd(), "sdkconfig.defaults")
    
    if not os.path.isfile(sdkconfig):
        sdkconfig = os.path.join(os.getcwd(), f"sdkconfig.{pioenv}")
    if not os.path.isfile(sdkconfig):
        sdkconfig = os.path.join(os.getcwd(), "sdkconfig")

    print(f"Đang dùng sdkconfig: {sdkconfig}")


    srmodels_dir = os.path.join(build_dir, "srmodels")
    srmodels_bin = os.path.join(srmodels_dir, "srmodels.bin")

    print(f"Đang pack model bằng movemodel.py...")
    print(f"   sdkconfig : {sdkconfig}")
    print(f"   model_path: {COMPONENT_PATH}")
    print(f"   build_path: {build_dir}")

    ret = subprocess.call([
        sys.executable, MODEL_SCRIPT,
        "-d1", sdkconfig,
        "-d2", COMPONENT_PATH,
        "-d3", build_dir
    ])

    if ret != 0 or not os.path.isfile(srmodels_bin):
        print("Pack model thất bại!")
        return

    print(f"Pack xong: {srmodels_bin}")

    port    = env.subst("$UPLOAD_PORT")
    esptool = os.path.join(
        os.path.expanduser("~\\.platformio\\packages\\tool-esptoolpy"),
        "esptool.py"
    )

    print(f"🚀 Flash vào {OFFSET}...")
    ret = subprocess.call([
        sys.executable, esptool,
        "--chip", "esp32s3",
        "--port", port,
        "--baud", "921600",
        "write_flash", OFFSET, srmodels_bin
    ])

    if ret == 0:
        print("Flash model thành công!")
    else:
        print("Flash model thất bại!")

env.AddPostAction("upload", flash_model)