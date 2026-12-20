#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Magpie {

inline bool IsValidSourceCropping(double left, double top, double right, double bottom,
	double width, double height, double minSize) noexcept {
	return std::isfinite(left) && std::isfinite(top) && std::isfinite(right) && std::isfinite(bottom) &&
		left >= 0 && top >= 0 && right >= 0 && bottom >= 0 &&
		width - left - right >= minSize && height - top - bottom >= minSize;
}

inline bool ComputeCroppingFromScreenRect(
	const RECT& baseSrcRect,
	const RECT& targetScreenRect,
	int minSize,
	float& outLeft,
	float& outTop,
	float& outRight,
	float& outBottom,
	RECT* outClampedRect = nullptr
) noexcept {
	if (minSize <= 0 || baseSrcRect.right <= baseSrcRect.left || baseSrcRect.bottom <= baseSrcRect.top) {
		return false;
	}

	const RECT clamped{
		std::max(baseSrcRect.left, targetScreenRect.left),
		std::max(baseSrcRect.top, targetScreenRect.top),
		std::min(baseSrcRect.right, targetScreenRect.right),
		std::min(baseSrcRect.bottom, targetScreenRect.bottom)
	};
	if (clamped.right - clamped.left < minSize || clamped.bottom - clamped.top < minSize) {
		return false;
	}

	const double left = double(clamped.left) - baseSrcRect.left;
	const double top = double(clamped.top) - baseSrcRect.top;
	const double right = double(baseSrcRect.right) - clamped.right;
	const double bottom = double(baseSrcRect.bottom) - clamped.bottom;
	const double width = double(baseSrcRect.right) - baseSrcRect.left;
	const double height = double(baseSrcRect.bottom) - baseSrcRect.top;
	if (!IsValidSourceCropping(left, top, right, bottom, width, height, double(minSize))) {
		return false;
	}

	outLeft = static_cast<float>(left);
	outTop = static_cast<float>(top);
	outRight = static_cast<float>(right);
	outBottom = static_cast<float>(bottom);
	if (outClampedRect) {
		*outClampedRect = clamped;
	}
	return true;
}

// These are uncropped, physical screen coordinates. Use the monitor bounds,
// not its work area or the future scaling window's position and size.
inline bool SourceWindowCoversMonitor(
	const RECT& frameRect, const RECT& clientRect, const RECT& monitorRect
) noexcept {
	if (monitorRect.left >= monitorRect.right || monitorRect.top >= monitorRect.bottom) {
		return false;
	}
	const auto covers = [&monitorRect](const RECT& rect) noexcept {
		return rect.left <= monitorRect.left && rect.top <= monitorRect.top &&
			rect.right >= monitorRect.right && rect.bottom >= monitorRect.bottom;
	};
	return covers(frameRect) || covers(clientRect);
}

// 窗口框架类型，与 SrcTracker 的 SrcWindowKind 一一对应。
enum class SourceWindowFrameKind : uint8_t {
	// 系统标题栏和边框，有阴影
	Native,
	// 无标题栏，系统边框（上边框可能自绘），有阴影
	NoTitleBar,
	// 无标题栏，边框取决于系统版本，有阴影
	NoBorder,
	// 无标题栏、边框和阴影，可能自绘非客户区
	NoNativeFrame,
	// 无标题栏，系统边框但上边框较粗，有阴影
	OnlyThickFrame
};

struct SourceWindowFrameInfo {
	SourceWindowFrameKind kind = SourceWindowFrameKind::Native;
	bool hasCustomNonclient = false;
};

inline bool GetClientScreenRectForGeometry(HWND hwnd, RECT& rect) noexcept {
	if (!GetClientRect(hwnd, &rect)) {
		return false;
	}
	POINT origin{};
	if (!ClientToScreen(hwnd, &origin)) {
		return false;
	}
	rect.left += origin.x;
	rect.right += origin.x;
	rect.top += origin.y;
	rect.bottom += origin.y;
	return true;
}

// 根据 DWM 非客户区渲染状态及窗口/客户区矩形对源窗口框架分类，逻辑与
// SrcTracker 保持一致，供启动前的预检和界面共用。
inline SourceWindowFrameInfo ClassifySourceWindowFrame(
	HWND hwnd, const RECT& windowRect, const RECT& clientRect
) noexcept {
	SourceWindowFrameInfo result;
	BOOL hasBorder = TRUE;
	const HRESULT hr = DwmGetWindowAttribute(hwnd, DWMWA_NCRENDERING_ENABLED, &hasBorder, sizeof(hasBorder));
	if (FAILED(hr) || !hasBorder) {
		// 无原生框架要么是因为无 WS_CAPTION 和 WS_THICKFRAME 样式，要么禁用了原生窗口框架
		// 以自绘标题栏和边框。
		result.kind = SourceWindowFrameKind::NoNativeFrame;
		result.hasCustomNonclient = (GetWindowLongPtrW(hwnd, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME)) != 0;
		return result;
	}

	if (windowRect.top == clientRect.top) {
		if (windowRect.left != clientRect.left && windowRect.right != clientRect.right && windowRect.bottom != clientRect.bottom) {
			// 左右下三边均存在边框，应视为存在上边框
			result.kind = SourceWindowFrameKind::NoTitleBar;
		} else {
			// 一个窗口要么有边框，要么没有。只要左右下三边中有一条边没有边框，就视为无边框窗口
			result.kind = SourceWindowFrameKind::NoBorder;
		}
	} else {
		const DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
		if (!(style & WS_CAPTION) && (style & WS_THICKFRAME)) {
			result.kind = SourceWindowFrameKind::OnlyThickFrame;
		} else {
			result.kind = SourceWindowFrameKind::Native;
		}
	}
	return result;
}

inline bool IsBorderlessFrameKind(SourceWindowFrameKind kind) noexcept {
	return kind == SourceWindowFrameKind::NoBorder || kind == SourceWindowFrameKind::NoNativeFrame;
}

// 无边框全屏（窗口全屏）窗口：没有任何系统标题栏/边框，且覆盖整个显示器。
// slim 允许这类窗口使用窗口模式缩放：输出窗口与游戏画面 1:1 等大，切屏时由
// 窗口协调逻辑让位给其他应用，切回后补帧立即继续。
inline bool IsBorderlessFullscreenSource(HWND hwnd) noexcept {
	if (!IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
		return false;
	}
	const HMONITOR hMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL);
	if (!hMon) {
		return false;
	}
	MONITORINFO mi{ .cbSize = sizeof(mi) };
	if (!GetMonitorInfoW(hMon, &mi)) {
		return false;
	}
	RECT frameRect{}, clientRect{};
	if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frameRect, sizeof(frameRect))) ||
		!GetClientScreenRectForGeometry(hwnd, clientRect)) {
		return false;
	}
	if (!SourceWindowCoversMonitor(frameRect, clientRect, mi.rcMonitor)) {
		return false;
	}
	RECT windowRect{};
	if (!GetWindowRect(hwnd, &windowRect)) {
		return false;
	}
	return IsBorderlessFrameKind(ClassifySourceWindowFrame(hwnd, windowRect, clientRect).kind);
}

}
