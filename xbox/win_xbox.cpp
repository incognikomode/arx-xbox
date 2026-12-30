// Windows calls that an Xbox app may not make, or that make no sense there. Each says "not possible", which Arx Libertatis can deal with.
// Licensed under the GNU General Public License version 3 or later, like Arx Libertatis.
#define NOMINMAX
#include <windows.h>
#include <fileapifromapp.h>
#include <cstdio>
// These exist for apps, but in libraries the console does not have
static HANDLE WINAPI mapping(HANDLE file, SECURITY_ATTRIBUTES * attributes, DWORD protect, DWORD high, DWORD low, const char *) {
	return CreateFileMappingW(file, attributes, protect, high, low, nullptr);
}
static BOOL WINAPI copyFile(const wchar_t * from, const wchar_t * to, BOOL failIfExists) {
	COPYFILE2_EXTENDED_PARAMETERS parameters = { sizeof(parameters) };
	parameters.dwCopyFlags = failIfExists ? COPY_FILE_FAIL_IF_EXISTS : 0;
	return SUCCEEDED(CopyFile2(from, to, &parameters));
}
// The plain calls may only open the app's own files, these also those on a USB drive
static DWORD WINAPI attributes(const wchar_t * path) {
	WIN32_FILE_ATTRIBUTE_DATA data;
	return GetFileAttributesExFromAppW(path, GetFileExInfoStandard, &data) ? data.dwFileAttributes : INVALID_FILE_ATTRIBUTES;
}
extern "C" {
static long long no() { return 0; }
static long failed() { return long(0x80004001); }
static int WINAPI message(void *, const wchar_t * text, const wchar_t * title, unsigned) {
	std::printf("MESSAGE %ls: %ls\n", title, text);
	std::fflush(stdout);
	return 1;
}
DWORD APIENTRY GetFileVersionInfoSizeW(LPCWSTR, LPDWORD) { return 0; }
BOOL APIENTRY GetFileVersionInfoW(LPCWSTR, DWORD, DWORD, LPVOID) { return FALSE; }
BOOL APIENTRY VerQueryValueW(LPCVOID, LPCWSTR, LPVOID *, PUINT) { return FALSE; }
long long MiniDumpWriteDump() { return 0; }
static void * g_none = reinterpret_cast<void *>(&no);
#define POINTER(name) void * __imp_##name = &g_none;
#define NONE(name) void * __imp_##name = reinterpret_cast<void *>(&no);
void * __imp_MessageBoxW = reinterpret_cast<void *>(&message);
void * __imp_SHGetFolderPathW = reinterpret_cast<void *>(&failed);
NONE(EnumerateLoadedModules64)
NONE(ExtractIconExW)
NONE(SendMessageW)
NONE(ShellExecuteW)
NONE(StackWalk64)
NONE(SymFunctionTableAccess64)
NONE(SymGetLineFromAddr64)
NONE(SymGetModuleBase64)
NONE(SymGetModuleInfo64)
NONE(SymGetOptions)
NONE(SymGetSymFromAddr64)
NONE(SymInitialize)
NONE(SymLoadModule64)
NONE(SymSetOptions)
NONE(UnDecorateSymbolName)
// OpenGL is never used here
POINTER(epoxy_glActiveTexture)
POINTER(epoxy_glAlphaFunc)
POINTER(epoxy_glBindBuffer)
POINTER(epoxy_glBindTexture)
POINTER(epoxy_glBlendFunc)
POINTER(epoxy_glBufferData)
POINTER(epoxy_glBufferStorage)
POINTER(epoxy_glBufferSubData)
POINTER(epoxy_glClear)
POINTER(epoxy_glClearColor)
POINTER(epoxy_glClearDepth)
POINTER(epoxy_glClearDepthf)
POINTER(epoxy_glClientActiveTexture)
POINTER(epoxy_glClientWaitSync)
POINTER(epoxy_glColorPointer)
POINTER(epoxy_glDebugMessageCallback)
POINTER(epoxy_glDebugMessageControl)
POINTER(epoxy_glDebugMessageInsert)
POINTER(epoxy_glDeleteBuffers)
POINTER(epoxy_glDeleteSync)
POINTER(epoxy_glDeleteTextures)
POINTER(epoxy_glDepthFunc)
POINTER(epoxy_glDepthMask)
POINTER(epoxy_glDisable)
POINTER(epoxy_glDisableClientState)
POINTER(epoxy_glDrawArrays)
POINTER(epoxy_glDrawElements)
POINTER(epoxy_glDrawElementsBaseVertex)
POINTER(epoxy_glDrawRangeElements)
POINTER(epoxy_glDrawRangeElementsBaseVertex)
POINTER(epoxy_glEnable)
POINTER(epoxy_glEnableClientState)
POINTER(epoxy_glFenceSync)
POINTER(epoxy_glFinish)
POINTER(epoxy_glFogCoordPointer)
POINTER(epoxy_glFogf)
POINTER(epoxy_glFogfv)
POINTER(epoxy_glFogi)
POINTER(epoxy_glFogx)
POINTER(epoxy_glGenBuffers)
POINTER(epoxy_glGenTextures)
POINTER(epoxy_glGetError)
POINTER(epoxy_glGetFloatv)
POINTER(epoxy_glGetIntegerv)
POINTER(epoxy_glGetString)
POINTER(epoxy_glLoadIdentity)
POINTER(epoxy_glLoadMatrixf)
POINTER(epoxy_glMapBuffer)
POINTER(epoxy_glMapBufferRange)
POINTER(epoxy_glMatrixMode)
POINTER(epoxy_glMinSampleShading)
POINTER(epoxy_glPixelStorei)
POINTER(epoxy_glPolygonMode)
POINTER(epoxy_glPolygonOffset)
POINTER(epoxy_glReadPixels)
POINTER(epoxy_glScalef)
POINTER(epoxy_glScissor)
POINTER(epoxy_glTexCoordPointer)
POINTER(epoxy_glTexEnvf)
POINTER(epoxy_glTexEnvi)
POINTER(epoxy_glTexImage2D)
POINTER(epoxy_glTexParameterf)
POINTER(epoxy_glTexParameteri)
POINTER(epoxy_glTranslatef)
POINTER(epoxy_glUnmapBuffer)
POINTER(epoxy_glVertexPointer)
POINTER(epoxy_glViewport)
POINTER(epoxy_gl_version)
NONE(epoxy_handle_external_wglMakeCurrent)
NONE(epoxy_has_gl_extension)
NONE(epoxy_is_desktop_gl)
void * __imp_CreateFileMappingA = reinterpret_cast<void *>(&mapping);
void * __imp_CopyFileW = reinterpret_cast<void *>(&copyFile);
NONE(GetSystemMetrics)
NONE(CommandLineToArgvW)
NONE(K32GetProcessMemoryInfo)
long long K32GetProcessMemoryInfo() { return 0; }
void * __imp_CreateFileW = reinterpret_cast<void *>(&CreateFileFromAppW);
void * __imp_GetFileAttributesW = reinterpret_cast<void *>(&attributes);
void * __imp_FindFirstFileExW = reinterpret_cast<void *>(&FindFirstFileExFromAppW);
}
