#!/bin/sh
# Alientek 桌面（systemui）通过 QProcess 直接启动本脚本路径，不经过登录 shell，
# 往往拿不到 /etc/profile.d 里为 Weston 配好的变量；若误用 eglfs 会与 Weston 争 DRM 导致秒退。
# 真二进制固定在 /usr/bin，本脚本仅负责对齐 Wayland 后 exec。

# QStandardPaths / 数据库：从桌面启动时 HOME 可能为空，导致路径异常
: "${HOME:=/root}"
export HOME

REALBIN="/usr/bin/appIntelligentDoor"

# 无 elogind 时 Weston 常在 /run/wayland-0；建 /run/user/<uid> 并 symlink，使 XDG 为合法会话目录（GPU+qmlglsink 需要）
_runu="/run/user/${UID:-0}"
if [ ! -d "$_runu" ]; then
	_runu="/run/user/0"
fi
mkdir -p "$_runu"
chmod 700 "$_runu" 2>/dev/null || true
_src=""
for _c in /run/wayland-0 /var/run/wayland-0 /tmp/wayland-0; do
	if [ -S "$_c" ]; then _src="$_c"; break; fi
done
if [ -n "$_src" ] && [ ! -S "$_runu/wayland-0" ]; then
	rm -f "$_runu/wayland-0"
	ln -sf "$_src" "$_runu/wayland-0"
fi

# 若父进程传的 XDG 与 socket 实际位置不一致（常见于 XDG_RUNTIME_DIR=/var/run），则重新发现
if [ -n "${WAYLAND_DISPLAY:-}" ] && [ -n "${XDG_RUNTIME_DIR:-}" ]; then
	if [ ! -S "${XDG_RUNTIME_DIR}/${WAYLAND_DISPLAY}" ]; then
		unset WAYLAND_DISPLAY
	fi
fi

if [ -z "${WAYLAND_DISPLAY:-}" ]; then
	for _w in "$_runu/wayland-0" /run/user/0/wayland-0 /run/wayland-0 /var/run/wayland-0 /tmp/wayland-0; do
		if [ -S "$_w" ]; then
			export XDG_RUNTIME_DIR="${_w%/*}"
			export WAYLAND_DISPLAY="${_w##*/}"
			break
		fi
	done
fi

# 存在 Wayland 合成器（Weston）时必须用 Qt wayland 客户端，才能与 systemui 同屏
if [ -n "${WAYLAND_DISPLAY:-}" ]; then
	case "${QT_QPA_PLATFORM:-}" in
	eglfs|eglfs:*|linuxfb|linuxfb:*|minimal|offscreen)
		export QT_QPA_PLATFORM=wayland
		;;
	"")
		export QT_QPA_PLATFORM=wayland
		;;
	esac
fi

unset DISPLAY

# Qt Virtual Keyboard：Wayland 客户端侧 qtvirtualkeyboard 常不可用；姓名输入由 QML 自建键盘。
# 仅在非 Wayland（如 eglfs）且未显式设置时默认启用，避免与 Weston 侧 IM 冲突导致闪退。
if [ -z "${WAYLAND_DISPLAY:-}" ] && [ -z "${QT_IM_MODULE:-}" ]; then
	export QT_IM_MODULE=qtvirtualkeyboard
elif [ -n "${WAYLAND_DISPLAY:-}" ]; then
	unset QT_IM_MODULE
fi

# 需要零拷贝时再打开（部分板子 Wayland+glupload 上 dmabuf 仍可能不稳，默认由应用内保守策略处理）
# export CAMERA_V4L2_IO_MODE=dmabuf

exec "$REALBIN" "$@"
