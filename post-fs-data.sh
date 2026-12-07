#!/system/bin/sh
MODDIR=${0%/*}

# Разрешаем работу AIDL HAL при включённом SELinux (Enforcing)
ksud sepolicy patch "allow su servicemanager binder call"
ksud sepolicy patch "allow su service_manager add"
ksud sepolicy patch "allow su irtx_device chr_file { open read write ioctl }"
ksud sepolicy patch "allow system_server su binder call"

chmod 755 "$MODDIR/mtk_ir_native"
stop vendor.ir-default
setsid "$MODDIR/mtk_ir_native" </dev/null >/dev/null 2>&1 &
