#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "../include/mgl/gl.h"

typedef struct {
    void **func;
    const char *name;
} wgl_sym_assign;

static void* load_gl_proc(HMODULE opengl_mod, const char *name) {
    void *p = (void*)wglGetProcAddress(name);
    if(p && p != (void*)1 && p != (void*)2 && p != (void*)3 && p != (void*)-1)
        return p;
    return (void*)GetProcAddress(opengl_mod, name);
}

int mgl_gl_load(mgl_gl *self) {
    memset(self, 0, sizeof(*self));

    HMODULE opengl_mod = LoadLibraryA("opengl32.dll");
    if(!opengl_mod) {
        fprintf(stderr, "mgl error: LoadLibrary(\"opengl32.dll\") failed\n");
        return -1;
    }
    self->gl_library = (void*)opengl_mod;

    /* Create a temporary dummy hidden window + WGL context so wglGetProcAddress works immediately */
    HINSTANCE hinst = GetModuleHandleW(NULL);
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hinst;
    wc.lpszClassName = L"MGLDummyGLClass";
    ATOM atom = RegisterClassW(&wc);

    HWND dummy_hwnd = CreateWindowExW(0, L"MGLDummyGLClass", L"", WS_POPUP,
                                      0, 0, 32, 32, NULL, NULL, hinst, NULL);
    HDC dummy_hdc = dummy_hwnd ? GetDC(dummy_hwnd) : NULL;
    HGLRC dummy_rc = NULL;
    HDC prev_dc = wglGetCurrentDC();
    HGLRC prev_rc = wglGetCurrentContext();

    if(!dummy_hwnd || !dummy_hdc) {
        fprintf(stderr, "mgl error: dummy window/dc failed (hwnd=%p hdc=%p err=%lu)\n", (void*)dummy_hwnd, (void*)dummy_hdc, (unsigned long)GetLastError());
    } else {
        PIXELFORMATDESCRIPTOR pfd;
        memset(&pfd, 0, sizeof(pfd));
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        pfd.cAlphaBits = 8;
        pfd.iLayerType = PFD_MAIN_PLANE;
        int pf = ChoosePixelFormat(dummy_hdc, &pfd);
        if(pf && SetPixelFormat(dummy_hdc, pf, &pfd)) {
            dummy_rc = wglCreateContext(dummy_hdc);
            if(!dummy_rc || !wglMakeCurrent(dummy_hdc, dummy_rc)) {
                fprintf(stderr, "mgl error: dummy wglCreateContext/wglMakeCurrent failed (rc=%p err=%lu)\n", (void*)dummy_rc, (unsigned long)GetLastError());
            }
        } else {
            fprintf(stderr, "mgl error: dummy ChoosePixelFormat/SetPixelFormat failed (pf=%d err=%lu)\n", pf, (unsigned long)GetLastError());
        }
    }

    const wgl_sym_assign required_syms[] = {
        { (void**)&self->glViewport, "glViewport" },
        { (void**)&self->glScissor, "glScissor" },
        { (void**)&self->glClearColor, "glClearColor" },
        { (void**)&self->glClear, "glClear" },
        { (void**)&self->glEnable, "glEnable" },
        { (void**)&self->glDisable, "glDisable" },
        { (void**)&self->glBlendFunc, "glBlendFunc" },
        { (void**)&self->glBlendFuncSeparate, "glBlendFuncSeparate" },
        { (void**)&self->glGenTextures, "glGenTextures" },
        { (void**)&self->glDeleteTextures, "glDeleteTextures" },
        { (void**)&self->glGetTexLevelParameteriv, "glGetTexLevelParameteriv" },
        { (void**)&self->glTexImage2D, "glTexImage2D" },
        { (void**)&self->glTexSubImage2D, "glTexSubImage2D" },
        { (void**)&self->glBindTexture, "glBindTexture" },
        { (void**)&self->glTexParameteri, "glTexParameteri" },
        { (void**)&self->glTexEnvi, "glTexEnvi" },
        { (void**)&self->glBegin, "glBegin" },
        { (void**)&self->glEnd, "glEnd" },
        { (void**)&self->glVertex3f, "glVertex3f" },
        { (void**)&self->glColor4ub, "glColor4ub" },
        { (void**)&self->glTexCoord2f, "glTexCoord2f" },
        { (void**)&self->glOrtho, "glOrtho" },
        { (void**)&self->glMatrixMode, "glMatrixMode" },
        { (void**)&self->glPushMatrix, "glPushMatrix" },
        { (void**)&self->glPopMatrix, "glPopMatrix" },
        { (void**)&self->glLoadIdentity, "glLoadIdentity" },
        { (void**)&self->glLoadMatrixf, "glLoadMatrixf" },
        { (void**)&self->glTranslatef, "glTranslatef" },
        { (void**)&self->glRotatef, "glRotatef" },
        { (void**)&self->glGenBuffers, "glGenBuffers" },
        { (void**)&self->glBindBuffer, "glBindBuffer" },
        { (void**)&self->glDeleteBuffers, "glDeleteBuffers" },
        { (void**)&self->glBufferData, "glBufferData" },
        { (void**)&self->glBufferSubData, "glBufferSubData" },
        { (void**)&self->glDrawArrays, "glDrawArrays" },
        { (void**)&self->glDrawElements, "glDrawElements" },
        { (void**)&self->glEnableClientState, "glEnableClientState" },
        { (void**)&self->glDisableClientState, "glDisableClientState" },
        { (void**)&self->glVertexPointer, "glVertexPointer" },
        { (void**)&self->glColorPointer, "glColorPointer" },
        { (void**)&self->glTexCoordPointer, "glTexCoordPointer" },
        { (void**)&self->glCompileShader, "glCompileShader" },
        { (void**)&self->glCreateProgram, "glCreateProgram" },
        { (void**)&self->glCreateShader, "glCreateShader" },
        { (void**)&self->glDeleteProgram, "glDeleteProgram" },
        { (void**)&self->glDeleteShader, "glDeleteShader" },
        { (void**)&self->glGetShaderiv, "glGetShaderiv" },
        { (void**)&self->glGetShaderInfoLog, "glGetShaderInfoLog" },
        { (void**)&self->glGetProgramiv, "glGetProgramiv" },
        { (void**)&self->glGetProgramInfoLog, "glGetProgramInfoLog" },
        { (void**)&self->glLinkProgram, "glLinkProgram" },
        { (void**)&self->glShaderSource, "glShaderSource" },
        { (void**)&self->glUseProgram, "glUseProgram" },
        { (void**)&self->glAttachShader, "glAttachShader" },
        { (void**)&self->glGetUniformLocation, "glGetUniformLocation" },
        { (void**)&self->glUniform1f, "glUniform1f" },
        { (void**)&self->glUniform2f, "glUniform2f" },
        { (void**)&self->glUniform3f, "glUniform3f" },
        { (void**)&self->glUniform4f, "glUniform4f" },
        { (void**)&self->glGetError, "glGetError" },
        { (void**)&self->glGetString, "glGetString" },
        { (void**)&self->glGetIntegerv, "glGetIntegerv" },
        { (void**)&self->glPixelStorei, "glPixelStorei" },
        { (void**)&self->glFlush, "glFlush" },
        { (void**)&self->glFinish, "glFinish" },
        { NULL, NULL }
    };

    int res = 0;
    for(int i = 0; required_syms[i].func; ++i) {
        *required_syms[i].func = load_gl_proc(opengl_mod, required_syms[i].name);
        if(!*required_syms[i].func) {
            fprintf(stderr, "mgl error: failed to load OpenGL function \"%s\"\n", required_syms[i].name);
            res = -1;
            break;
        }
    }

    self->glGenerateMipmap = (void (*)(unsigned int))load_gl_proc(opengl_mod, "glGenerateMipmap");
    self->wglSwapIntervalEXT = (int (*)(int))load_gl_proc(opengl_mod, "wglSwapIntervalEXT");

    if(dummy_rc) {
        wglMakeCurrent(prev_dc, prev_rc);
        wglDeleteContext(dummy_rc);
    }
    if(dummy_hdc && dummy_hwnd)
        ReleaseDC(dummy_hwnd, dummy_hdc);
    if(dummy_hwnd)
        DestroyWindow(dummy_hwnd);
    if(atom)
        UnregisterClassW(L"MGLDummyGLClass", hinst);

    if(res != 0)
        mgl_gl_unload(self);
    return res;
}

void mgl_gl_unload(mgl_gl *self) {
    if(self->gl_library) {
        FreeLibrary((HMODULE)self->gl_library);
        self->gl_library = NULL;
    }
}

#endif /* _WIN32 */
