# PlatformIO post-script: when uploading over Wi-Fi (espota), pass the OTA password.
# Serial (esptool) uploads are left alone, so one environment per sketch serves both.
Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

if env.subst("$UPLOADER").endswith("espota.py"):
    # espota's --debug prints its options, including the password, so drop it.
    env.Replace(UPLOADERFLAGS=[f for f in env["UPLOADERFLAGS"] if f != "--debug"])
    password = env.GetProjectOption("custom_ota_password", "")
    if password:
        env.Append(UPLOADERFLAGS=["--auth=" + password])
