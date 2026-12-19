//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Dear ImGui DX9/Win32 hook, thread-safe renderer, and LuaJIT API.
//
//=============================================================================//

#include "cbase.h"
#include "kinetra_imgui.h"
#include "kinetra_lua.h"
#include "kinetra_lua_client.h"
#include "filesystem.h"
#include "tier0/threadtools.h"
#include "input.h"
#include "ienginevgui.h"
#include "vgui/ISurface.h"
#include <vgui_controls/Controls.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d9.h>

#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx9.h"
#include "lua.hpp"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam );

static ConVar cl_imgui_demo( "cl_imgui_demo", "0", 0, "Show the Dear ImGui demo window." );
static ConVar cl_imgui_cursor( "cl_imgui_cursor", "0", 0, "Enable interactive Dear ImGui cursor capture (or toggle with F8 / INSERT)." );

static CKinetraImGui g_KinetraImGui;

CKinetraImGui &KinetraImGui()
{
	return g_KinetraImGui;
}

//-----------------------------------------------------------------------------
// DX9 / Win32 Hook State & Thread Synchronization
//-----------------------------------------------------------------------------

typedef HRESULT ( APIENTRY *Dx9EndSceneFn_t )( IDirect3DDevice9 *pDevice );
typedef HRESULT ( APIENTRY *Dx9ResetFn_t )( IDirect3DDevice9 *pDevice, D3DPRESENT_PARAMETERS *pPresentationParameters );

static Dx9EndSceneFn_t	s_pfnOriginalEndScene	= NULL;
static Dx9ResetFn_t		s_pfnOriginalReset		= NULL;
static void				*s_pTargetEndScene		= NULL;
static void				*s_pTargetReset			= NULL;

static IDirect3DDevice9	*s_pDevice				= NULL;
static HWND				s_hWnd					= NULL;
static WNDPROC			s_pfnOriginalWndProc	= NULL;
static bool				s_bUnicodeWnd			= false;

static CThreadMutex		s_ContextLock;
static CThreadMutex		s_SnapshotLock;
static ImDrawData		s_SnapshotDrawData;

struct KinetraImGuiCallback_t
{
	CUtlString	id;
	int			luaRef;
};

static CUtlVector<KinetraImGuiCallback_t *> s_LuaCallbacks;

static void FreeSnapshotDrawData()
{
	for ( int i = 0; i < s_SnapshotDrawData.CmdLists.Size; ++i )
	{
		IM_DELETE( s_SnapshotDrawData.CmdLists[i] );
	}
	s_SnapshotDrawData.Clear();
}

static LRESULT CALLBACK Kinetra_WndProc( HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam )
{
	if ( uMsg == WM_KEYDOWN && ( ( lParam & ( 1 << 30 ) ) == 0 ) )
	{
		if ( wParam == VK_F9 )
		{
			g_KinetraImGui.SetMenuOpen( !g_KinetraImGui.IsMenuOpen() );
			return TRUE;
		}
		if ( wParam == VK_INSERT || wParam == VK_F8 )
		{
			g_KinetraImGui.SetCursorEnabled( !g_KinetraImGui.IsCursorEnabled() );
		}
	}

	if ( g_KinetraImGui.IsReady() && ImGui::GetCurrentContext() )
	{
		if ( ImGui_ImplWin32_WndProcHandler( hWnd, uMsg, wParam, lParam ) )
			return TRUE;

		const ImGuiIO &io = ImGui::GetIO();
		const bool bCursorActive = g_KinetraImGui.IsCursorEnabled() || cl_imgui_cursor.GetBool();
		if ( bCursorActive )
		{
			switch ( uMsg )
			{
			case WM_MOUSEMOVE:
			case WM_LBUTTONDOWN:
			case WM_LBUTTONUP:
			case WM_LBUTTONDBLCLK:
			case WM_RBUTTONDOWN:
			case WM_RBUTTONUP:
			case WM_RBUTTONDBLCLK:
			case WM_MBUTTONDOWN:
			case WM_MBUTTONUP:
			case WM_MBUTTONDBLCLK:
			case WM_MOUSEWHEEL:
			case WM_MOUSEHWHEEL:
				if ( io.WantCaptureMouse )
					return TRUE;
				break;

			case WM_KEYDOWN:
			case WM_KEYUP:
			case WM_SYSKEYDOWN:
			case WM_SYSKEYUP:
			case WM_CHAR:
				if ( io.WantCaptureKeyboard )
					return TRUE;
				break;
			}
		}
	}

	return s_bUnicodeWnd
		? CallWindowProcW( s_pfnOriginalWndProc, hWnd, uMsg, wParam, lParam )
		: CallWindowProcA( s_pfnOriginalWndProc, hWnd, uMsg, wParam, lParam );
}

static bool InitImGuiFromDx9Device( IDirect3DDevice9 *pDevice )
{
	D3DDEVICE_CREATION_PARAMETERS cp;
	memset( &cp, 0, sizeof( cp ) );
	if ( FAILED( pDevice->GetCreationParameters( &cp ) ) || !cp.hFocusWindow )
		return false;

	s_pDevice = pDevice;
	s_hWnd = cp.hFocusWindow;
	s_bUnicodeWnd = ( IsWindowUnicode( s_hWnd ) != FALSE );

	if ( !ImGui::GetCurrentContext() )
	{
		IMGUI_CHECKVERSION();
		ImGui::CreateContext();
		ImGuiIO &io = ImGui::GetIO();
		io.IniFilename = NULL;
		io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
		ImGui::StyleColorsDark();
	}

	ImGui_ImplWin32_Init( s_hWnd );
	ImGui_ImplDX9_Init( s_pDevice );
	ImGui_ImplDX9_CreateDeviceObjects();

	if ( !s_pfnOriginalWndProc )
	{
		if ( s_bUnicodeWnd )
		{
			s_pfnOriginalWndProc = reinterpret_cast<WNDPROC>(
				SetWindowLongPtrW( s_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>( Kinetra_WndProc ) ) );
		}
		else
		{
			s_pfnOriginalWndProc = reinterpret_cast<WNDPROC>(
				SetWindowLongPtrA( s_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>( Kinetra_WndProc ) ) );
		}
	}

	return true;
}

static HRESULT APIENTRY Hooked_EndScene( IDirect3DDevice9 *pDevice )
{
	static volatile LONG s_lInEndScene = 0;
	if ( InterlockedCompareExchange( &s_lInEndScene, 1, 0 ) == 0 )
	{
		g_KinetraImGui.OnDx9EndScene( pDevice );
		InterlockedExchange( &s_lInEndScene, 0 );
	}
	return s_pfnOriginalEndScene( pDevice );
}

static HRESULT APIENTRY Hooked_Reset( IDirect3DDevice9 *pDevice, D3DPRESENT_PARAMETERS *pPresentationParameters )
{
	return static_cast<HRESULT>( g_KinetraImGui.OnDx9Reset( pDevice, pPresentationParameters ) );
}

//-----------------------------------------------------------------------------
// CKinetraImGui Lifecycle & DX9 Hooks
//-----------------------------------------------------------------------------

CKinetraImGui::CKinetraImGui()
	: m_bInitialized( false )
	, m_bHooksInstalled( false )
	, m_bDx9Initialized( false )
	, m_bShuttingDown( false )
	, m_bCursorEnabled( false )
	, m_bMenuOpen( false )
	, m_bAppliedDeactivateMouse( false )
	, m_bActivatedPauseMenu( false )
	, m_nLastFrameCount( -1 )
	, m_pBoundLuaState( NULL )
{
}

CKinetraImGui::~CKinetraImGui()
{
	Shutdown();
}

bool CKinetraImGui::InstallDx9Hooks()
{
	if ( m_bHooksInstalled )
		return true;

	IDirect3D9 *pD3D = Direct3DCreate9( D3D_SDK_VERSION );
	if ( !pD3D )
	{
		Warning( "[Kinetra/ImGui] Direct3DCreate9 failed; ImGui rendering disabled.\n" );
		return false;
	}

	WNDCLASSEXA wc;
	memset( &wc, 0, sizeof( wc ) );
	wc.cbSize = sizeof( wc );
	wc.style = CS_CLASSDC;
	wc.lpfnWndProc = DefWindowProcA;
	wc.hInstance = GetModuleHandleA( NULL );
	wc.lpszClassName = "KinetraDummyDX9Class";

	ATOM atom = RegisterClassExA( &wc );
	HWND hDummyWnd = CreateWindowExA( 0, wc.lpszClassName, "KinetraDummy", WS_OVERLAPPEDWINDOW,
		0, 0, 100, 100, NULL, NULL, wc.hInstance, NULL );

	if ( !hDummyWnd )
	{
		pD3D->Release();
		if ( atom ) UnregisterClassA( wc.lpszClassName, wc.hInstance );
		return false;
	}

	D3DPRESENT_PARAMETERS d3dpp;
	memset( &d3dpp, 0, sizeof( d3dpp ) );
	d3dpp.Windowed = TRUE;
	d3dpp.SwapEffect = D3DSWAPEFFECT_DISCARD;
	d3dpp.hDeviceWindow = hDummyWnd;

	IDirect3DDevice9 *pDummyDevice = NULL;
	HRESULT hr = pD3D->CreateDevice( D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hDummyWnd,
		D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_DISABLE_DRIVER_MANAGEMENT,
		&d3dpp, &pDummyDevice );

	if ( FAILED( hr ) || !pDummyDevice )
	{
		hr = pD3D->CreateDevice( D3DADAPTER_DEFAULT, D3DDEVTYPE_NULLREF, hDummyWnd,
			D3DCREATE_SOFTWARE_VERTEXPROCESSING, &d3dpp, &pDummyDevice );
	}

	if ( FAILED( hr ) || !pDummyDevice )
	{
		Warning( "[Kinetra/ImGui] Failed to create dummy DX9 device (0x%08X).\n", hr );
		DestroyWindow( hDummyWnd );
		if ( atom ) UnregisterClassA( wc.lpszClassName, wc.hInstance );
		pD3D->Release();
		return false;
	}

	void **pVTable = *reinterpret_cast<void ***>( pDummyDevice );
	s_pTargetReset = pVTable[16];
	s_pTargetEndScene = pVTable[42];

	pDummyDevice->Release();
	pD3D->Release();
	DestroyWindow( hDummyWnd );
	if ( atom ) UnregisterClassA( wc.lpszClassName, wc.hInstance );

	if ( MH_Initialize() != MH_OK )
	{
		Warning( "[Kinetra/ImGui] MH_Initialize failed.\n" );
		return false;
	}

	if ( MH_CreateHook( s_pTargetEndScene, reinterpret_cast<void *>( Hooked_EndScene ),
			reinterpret_cast<void **>( &s_pfnOriginalEndScene ) ) != MH_OK ||
		 MH_CreateHook( s_pTargetReset, reinterpret_cast<void *>( Hooked_Reset ),
			reinterpret_cast<void **>( &s_pfnOriginalReset ) ) != MH_OK )
	{
		Warning( "[Kinetra/ImGui] MH_CreateHook for DX9 failed.\n" );
		MH_Uninitialize();
		return false;
	}

	if ( MH_EnableHook( MH_ALL_HOOKS ) != MH_OK )
	{
		Warning( "[Kinetra/ImGui] MH_EnableHook failed.\n" );
		MH_Uninitialize();
		return false;
	}

	m_bHooksInstalled = true;
	Msg( "[Kinetra/ImGui] Installed DX9 EndScene/Reset hooks.\n" );
	return true;
}

void CKinetraImGui::RemoveDx9Hooks()
{
	if ( !m_bHooksInstalled )
		return;

	MH_DisableHook( MH_ALL_HOOKS );
	MH_RemoveHook( MH_ALL_HOOKS );
	MH_Uninitialize();

	s_pfnOriginalEndScene = NULL;
	s_pfnOriginalReset = NULL;
	s_pTargetEndScene = NULL;
	s_pTargetReset = NULL;
	m_bHooksInstalled = false;
}

bool CKinetraImGui::Init()
{
	if ( m_bInitialized )
		return true;

	m_bShuttingDown = false;
	m_bInitialized = true;

	InstallDx9Hooks();
	return true;
}

void CKinetraImGui::Shutdown()
{
	if ( !m_bInitialized )
		return;

	m_bShuttingDown = true;
	SetCursorEnabled( false );
	ClearLuaCallbacks();

	RemoveDx9Hooks();

	s_ContextLock.Lock();
	s_SnapshotLock.Lock();
	FreeSnapshotDrawData();
	s_SnapshotLock.Unlock();

	if ( s_hWnd && s_pfnOriginalWndProc )
	{
		if ( s_bUnicodeWnd )
		{
			SetWindowLongPtrW( s_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>( s_pfnOriginalWndProc ) );
		}
		else
		{
			SetWindowLongPtrA( s_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>( s_pfnOriginalWndProc ) );
		}
		s_pfnOriginalWndProc = NULL;
	}

	if ( m_bDx9Initialized )
	{
		ImGui_ImplDX9_Shutdown();
		ImGui_ImplWin32_Shutdown();
		if ( ImGui::GetCurrentContext() )
		{
			ImGui::DestroyContext();
		}
		m_bDx9Initialized = false;
	}

	s_pDevice = NULL;
	s_hWnd = NULL;
	m_bInitialized = false;
	s_ContextLock.Unlock();
}

void CKinetraImGui::OnDx9EndScene( IDirect3DDevice9 *pDevice )
{
	if ( m_bShuttingDown || !pDevice )
		return;

	if ( !m_bDx9Initialized )
	{
		s_ContextLock.Lock();
		if ( !m_bDx9Initialized && !m_bShuttingDown )
		{
			if ( InitImGuiFromDx9Device( pDevice ) )
			{
				m_bDx9Initialized = true;
			}
		}
		s_ContextLock.Unlock();
	}

	if ( !m_bDx9Initialized || pDevice != s_pDevice )
		return;

	s_SnapshotLock.Lock();
	if ( s_SnapshotDrawData.Valid && s_SnapshotDrawData.CmdListsCount > 0 )
	{
		DWORD dwOldSrgb = 0;
		pDevice->GetRenderState( D3DRS_SRGBWRITEENABLE, &dwOldSrgb );
		pDevice->SetRenderState( D3DRS_SRGBWRITEENABLE, FALSE );

		ImGui_ImplDX9_RenderDrawData( &s_SnapshotDrawData );

		pDevice->SetRenderState( D3DRS_SRGBWRITEENABLE, dwOldSrgb );
	}
	s_SnapshotLock.Unlock();
}

long CKinetraImGui::OnDx9Reset( IDirect3DDevice9 *pDevice, D3DPRESENT_PARAMETERS *pParams )
{
	s_ContextLock.Lock();
	const bool bTargetDevice = ( m_bDx9Initialized && pDevice == s_pDevice );
	if ( bTargetDevice )
	{
		s_SnapshotLock.Lock();
		FreeSnapshotDrawData();
		s_SnapshotLock.Unlock();

		ImGui_ImplDX9_InvalidateDeviceObjects();
	}

	const HRESULT hr = s_pfnOriginalReset( pDevice, pParams );

	if ( bTargetDevice && SUCCEEDED( hr ) )
	{
		ImGui_ImplDX9_CreateDeviceObjects();
	}
	s_ContextLock.Unlock();

	return static_cast<long>( hr );
}

void CKinetraImGui::SetCursorEnabled( bool bEnabled )
{
	m_bCursorEnabled = bEnabled;
	cl_imgui_cursor.SetValue( bEnabled ? 1 : 0 );
}

void CKinetraImGui::SetMenuOpen( bool bOpen )
{
	m_bMenuOpen = bOpen;
	SetCursorEnabled( bOpen );
}

void CKinetraImGui::UpdateCursorState()
{
	const bool bWantCursor = m_bCursorEnabled || cl_imgui_cursor.GetBool();
	if ( ImGui::GetCurrentContext() )
	{
		ImGui::GetIO().MouseDrawCursor = bWantCursor;
	}

	if ( bWantCursor && !m_bAppliedDeactivateMouse )
	{
		if ( engine && engine->IsInGame() && enginevgui && !enginevgui->IsGameUIVisible() )
		{
			engine->ClientCmd_Unrestricted( "gameui_activate" );
			m_bActivatedPauseMenu = true;
		}
		m_bAppliedDeactivateMouse = true;
	}
	else if ( !bWantCursor && m_bAppliedDeactivateMouse )
	{
		if ( m_bActivatedPauseMenu && engine && engine->IsInGame() && enginevgui && enginevgui->IsGameUIVisible() )
		{
			engine->ClientCmd_Unrestricted( "gameui_hide" );
		}
		m_bActivatedPauseMenu = false;
		m_bAppliedDeactivateMouse = false;
	}
}

void CKinetraImGui::ClearLuaCallbacks()
{
	if ( m_pBoundLuaState )
	{
		for ( int i = 0; i < s_LuaCallbacks.Count(); ++i )
		{
			if ( s_LuaCallbacks[i]->luaRef != LUA_NOREF )
			{
				luaL_unref( m_pBoundLuaState, LUA_REGISTRYINDEX, s_LuaCallbacks[i]->luaRef );
			}
		}
	}
	s_LuaCallbacks.PurgeAndDeleteElements();
	m_pBoundLuaState = NULL;
}

void CKinetraImGui::InvokeLuaRenderCallbacks()
{
	if ( !m_pBoundLuaState || s_LuaCallbacks.Count() == 0 )
		return;

	lua_State *L = m_pBoundLuaState;
	for ( int i = 0; i < s_LuaCallbacks.Count(); ++i )
	{
		KinetraImGuiCallback_t *pCb = s_LuaCallbacks[i];
		lua_rawgeti( L, LUA_REGISTRYINDEX, pCb->luaRef );
		if ( lua_isfunction( L, -1 ) )
		{
			if ( lua_pcall( L, 0, 0, 0 ) != 0 )
			{
				Warning( "[Kinetra/ImGui] Lua callback '%s' error: %s\n",
					pCb->id.Get(), lua_tostring( L, -1 ) );
				lua_pop( L, 1 );
			}
		}
		else
		{
			lua_pop( L, 1 );
		}
	}
}

void CKinetraImGui::PublishDrawDataSnapshot()
{
	ImDrawData *pSrc = ImGui::GetDrawData();
	s_SnapshotLock.Lock();
	FreeSnapshotDrawData();

	if ( pSrc && pSrc->Valid )
	{
		s_SnapshotDrawData.DisplayPos = pSrc->DisplayPos;
		s_SnapshotDrawData.DisplaySize = pSrc->DisplaySize;
		s_SnapshotDrawData.FramebufferScale = pSrc->FramebufferScale;
		s_SnapshotDrawData.OwnerViewport = NULL;
		for ( int i = 0; i < pSrc->CmdListsCount; ++i )
		{
			ImDrawList *pCloned = pSrc->CmdLists[i]->CloneOutput();
			s_SnapshotDrawData.CmdLists.push_back( pCloned );
			s_SnapshotDrawData.CmdListsCount = s_SnapshotDrawData.CmdLists.Size;
			s_SnapshotDrawData.TotalVtxCount += pCloned->VtxBuffer.Size;
			s_SnapshotDrawData.TotalIdxCount += pCloned->IdxBuffer.Size;
		}
		s_SnapshotDrawData.Valid = true;
	}
	s_SnapshotLock.Unlock();
}

void CKinetraImGui::RenderMainThreadFrame()
{
	if ( !m_bInitialized || m_bShuttingDown || !m_bDx9Initialized )
		return;

	const int nFrame = gpGlobals ? gpGlobals->framecount : 0;
	if ( nFrame != 0 && nFrame == m_nLastFrameCount )
		return;
	m_nLastFrameCount = nFrame;

	const bool bShowDemo = cl_imgui_demo.GetBool();
	if ( !bShowDemo && !m_bMenuOpen && s_LuaCallbacks.Count() == 0 )
	{
		UpdateCursorState();
		s_SnapshotLock.Lock();
		if ( s_SnapshotDrawData.Valid )
		{
			FreeSnapshotDrawData();
		}
		s_SnapshotLock.Unlock();
		return;
	}

	s_ContextLock.Lock();
	if ( !m_bDx9Initialized || !ImGui::GetCurrentContext() || !ImGui::GetIO().Fonts->IsBuilt() )
	{
		s_ContextLock.Unlock();
		return;
	}

	UpdateCursorState();

	ImGui_ImplWin32_NewFrame();
	ImGui::NewFrame();

	if ( bShowDemo )
	{
		bool bOpen = true;
		ImGui::ShowDemoWindow( &bOpen );
		if ( !bOpen )
		{
			cl_imgui_demo.SetValue( 0 );
		}
	}

	if ( m_bMenuOpen )
	{
		RenderCoreMenu();
	}

	InvokeLuaRenderCallbacks();

	ImGui::Render();
	PublishDrawDataSnapshot();
	s_ContextLock.Unlock();
}

//-----------------------------------------------------------------------------
// Lua Bindings: kinetra.imgui.*
//-----------------------------------------------------------------------------

static bool CheckImGuiFrameActive( lua_State *L )
{
	if ( !ImGui::GetCurrentContext() )
	{
		luaL_error( L, "ImGui context is not initialized yet (wait until first DX9 frame or draw inside AddRenderCallback)." );
		return false;
	}
	return true;
}

int Lua_ImGui_AddRenderCallback( lua_State *L )
{
	const char *pszId = luaL_checkstring( L, 1 );
	luaL_checktype( L, 2, LUA_TFUNCTION );

	g_KinetraImGui.m_pBoundLuaState = L;

	// Replace existing callback with the same id if present.
	for ( int i = 0; i < s_LuaCallbacks.Count(); ++i )
	{
		if ( V_strcmp( s_LuaCallbacks[i]->id.Get(), pszId ) == 0 )
		{
			luaL_unref( L, LUA_REGISTRYINDEX, s_LuaCallbacks[i]->luaRef );
			lua_pushvalue( L, 2 );
			s_LuaCallbacks[i]->luaRef = luaL_ref( L, LUA_REGISTRYINDEX );
			return 0;
		}
	}

	KinetraImGuiCallback_t *pCb = new KinetraImGuiCallback_t;
	pCb->id = pszId;
	lua_pushvalue( L, 2 );
	pCb->luaRef = luaL_ref( L, LUA_REGISTRYINDEX );
	s_LuaCallbacks.AddToTail( pCb );
	return 0;
}

int Lua_ImGui_RemoveRenderCallback( lua_State *L )
{
	const char *pszId = luaL_checkstring( L, 1 );
	for ( int i = 0; i < s_LuaCallbacks.Count(); ++i )
	{
		if ( V_strcmp( s_LuaCallbacks[i]->id.Get(), pszId ) == 0 )
		{
			if ( g_KinetraImGui.m_pBoundLuaState && s_LuaCallbacks[i]->luaRef != LUA_NOREF )
			{
				luaL_unref( g_KinetraImGui.m_pBoundLuaState, LUA_REGISTRYINDEX, s_LuaCallbacks[i]->luaRef );
			}
			delete s_LuaCallbacks[i];
			s_LuaCallbacks.Remove( i );
			lua_pushboolean( L, 1 );
			return 1;
		}
	}
	lua_pushboolean( L, 0 );
	return 1;
}

int Lua_ImGui_SetCursorEnabled( lua_State *L )
{
	const bool bEnabled = ( lua_toboolean( L, 1 ) != 0 );
	g_KinetraImGui.SetCursorEnabled( bEnabled );
	return 0;
}

int Lua_ImGui_IsCursorEnabled( lua_State *L )
{
	lua_pushboolean( L, ( g_KinetraImGui.IsCursorEnabled() || cl_imgui_cursor.GetBool() ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_IsReady( lua_State *L )
{
	lua_pushboolean( L, g_KinetraImGui.IsReady() ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_WantCaptureMouse( lua_State *L )
{
	lua_pushboolean( L, ( ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_WantCaptureKeyboard( lua_State *L )
{
	lua_pushboolean( L, ( ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_GetDisplaySize( lua_State *L )
{
	if ( ImGui::GetCurrentContext() )
	{
		const ImVec2 sz = ImGui::GetIO().DisplaySize;
		lua_pushnumber( L, sz.x );
		lua_pushnumber( L, sz.y );
	}
	else
	{
		lua_pushnumber( L, 0.0 );
		lua_pushnumber( L, 0.0 );
	}
	return 2;
}

static int Lua_ImGui_ShowDemoWindow( lua_State *L )
{
	CheckImGuiFrameActive( L );
	bool bOpen = lua_isnoneornil( L, 1 ) ? true : ( lua_toboolean( L, 1 ) != 0 );
	ImGui::ShowDemoWindow( &bOpen );
	lua_pushboolean( L, bOpen ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_SetNextWindowPos( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const float x = static_cast<float>( luaL_checknumber( L, 1 ) );
	const float y = static_cast<float>( luaL_checknumber( L, 2 ) );
	const ImGuiCond cond = static_cast<ImGuiCond>( luaL_optinteger( L, 3, ImGuiCond_FirstUseEver ) );
	const float px = static_cast<float>( luaL_optnumber( L, 4, 0.0 ) );
	const float py = static_cast<float>( luaL_optnumber( L, 5, 0.0 ) );
	ImGui::SetNextWindowPos( ImVec2( x, y ), cond, ImVec2( px, py ) );
	return 0;
}

static int Lua_ImGui_SetNextWindowSize( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const float w = static_cast<float>( luaL_checknumber( L, 1 ) );
	const float h = static_cast<float>( luaL_checknumber( L, 2 ) );
	const ImGuiCond cond = static_cast<ImGuiCond>( luaL_optinteger( L, 3, ImGuiCond_FirstUseEver ) );
	ImGui::SetNextWindowSize( ImVec2( w, h ), cond );
	return 0;
}

static int Lua_ImGui_SetNextWindowBgAlpha( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::SetNextWindowBgAlpha( static_cast<float>( luaL_checknumber( L, 1 ) ) );
	return 0;
}

static int Lua_ImGui_Begin( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszName = luaL_checkstring( L, 1 );
	const bool bHasOpen = !lua_isnoneornil( L, 2 );
	bool bOpen = bHasOpen ? ( lua_toboolean( L, 2 ) != 0 ) : true;
	const ImGuiWindowFlags flags = static_cast<ImGuiWindowFlags>( luaL_optinteger( L, 3, 0 ) );

	const bool bVisible = ImGui::Begin( pszName, bHasOpen ? &bOpen : NULL, flags );
	lua_pushboolean( L, bVisible ? 1 : 0 );
	lua_pushboolean( L, bOpen ? 1 : 0 );
	return 2;
}

static int Lua_ImGui_End( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::End();
	return 0;
}

static int Lua_ImGui_BeginChild( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszId = luaL_checkstring( L, 1 );
	const float w = static_cast<float>( luaL_optnumber( L, 2, 0.0 ) );
	const float h = static_cast<float>( luaL_optnumber( L, 3, 0.0 ) );
	const ImGuiChildFlags childFlags = ( !lua_isnoneornil( L, 4 ) && lua_toboolean( L, 4 ) ) ? ImGuiChildFlags_Borders : 0;
	const ImGuiWindowFlags winFlags = static_cast<ImGuiWindowFlags>( luaL_optinteger( L, 5, 0 ) );
	lua_pushboolean( L, ImGui::BeginChild( pszId, ImVec2( w, h ), childFlags, winFlags ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_EndChild( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::EndChild();
	return 0;
}

static int Lua_ImGui_Text( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszText = luaL_checkstring( L, 1 );
	ImGui::TextUnformatted( pszText );
	return 0;
}

static int Lua_ImGui_TextColored( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const float r = static_cast<float>( luaL_checknumber( L, 1 ) );
	const float g = static_cast<float>( luaL_checknumber( L, 2 ) );
	const float b = static_cast<float>( luaL_checknumber( L, 3 ) );
	const float a = static_cast<float>( luaL_checknumber( L, 4 ) );
	const char *pszText = luaL_checkstring( L, 5 );
	ImGui::TextColored( ImVec4( r, g, b, a ), "%s", pszText );
	return 0;
}

static int Lua_ImGui_TextWrapped( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::TextWrapped( "%s", luaL_checkstring( L, 1 ) );
	return 0;
}

static int Lua_ImGui_BulletText( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::BulletText( "%s", luaL_checkstring( L, 1 ) );
	return 0;
}

static int Lua_ImGui_Separator( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::Separator();
	return 0;
}

static int Lua_ImGui_SeparatorText( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::SeparatorText( luaL_checkstring( L, 1 ) );
	return 0;
}

static int Lua_ImGui_SameLine( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const float offset = static_cast<float>( luaL_optnumber( L, 1, 0.0 ) );
	const float spacing = static_cast<float>( luaL_optnumber( L, 2, -1.0 ) );
	ImGui::SameLine( offset, spacing );
	return 0;
}

static int Lua_ImGui_Spacing( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::Spacing();
	return 0;
}

static int Lua_ImGui_Indent( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::Indent( static_cast<float>( luaL_optnumber( L, 1, 0.0 ) ) );
	return 0;
}

static int Lua_ImGui_Unindent( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::Unindent( static_cast<float>( luaL_optnumber( L, 1, 0.0 ) ) );
	return 0;
}

static int Lua_ImGui_Button( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	const float w = static_cast<float>( luaL_optnumber( L, 2, 0.0 ) );
	const float h = static_cast<float>( luaL_optnumber( L, 3, 0.0 ) );
	lua_pushboolean( L, ImGui::Button( pszLabel, ImVec2( w, h ) ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_SmallButton( lua_State *L )
{
	CheckImGuiFrameActive( L );
	lua_pushboolean( L, ImGui::SmallButton( luaL_checkstring( L, 1 ) ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_Checkbox( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	bool bVal = ( lua_toboolean( L, 2 ) != 0 );
	const bool bChanged = ImGui::Checkbox( pszLabel, &bVal );
	lua_pushboolean( L, bChanged ? 1 : 0 );
	lua_pushboolean( L, bVal ? 1 : 0 );
	return 2;
}

static int Lua_ImGui_SliderFloat( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	float flVal = static_cast<float>( luaL_checknumber( L, 2 ) );
	const float flMin = static_cast<float>( luaL_checknumber( L, 3 ) );
	const float flMax = static_cast<float>( luaL_checknumber( L, 4 ) );
	const char *pszFmt = luaL_optstring( L, 5, "%.3f" );
	const bool bChanged = ImGui::SliderFloat( pszLabel, &flVal, flMin, flMax, pszFmt );
	lua_pushboolean( L, bChanged ? 1 : 0 );
	lua_pushnumber( L, flVal );
	return 2;
}

static int Lua_ImGui_SliderInt( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	int nVal = static_cast<int>( luaL_checkinteger( L, 2 ) );
	const int nMin = static_cast<int>( luaL_checkinteger( L, 3 ) );
	const int nMax = static_cast<int>( luaL_checkinteger( L, 4 ) );
	const char *pszFmt = luaL_optstring( L, 5, "%d" );
	const bool bChanged = ImGui::SliderInt( pszLabel, &nVal, nMin, nMax, pszFmt );
	lua_pushboolean( L, bChanged ? 1 : 0 );
	lua_pushinteger( L, nVal );
	return 2;
}

static int Lua_ImGui_DragFloat( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	float flVal = static_cast<float>( luaL_checknumber( L, 2 ) );
	const float flSpeed = static_cast<float>( luaL_optnumber( L, 3, 1.0 ) );
	const float flMin = static_cast<float>( luaL_optnumber( L, 4, 0.0 ) );
	const float flMax = static_cast<float>( luaL_optnumber( L, 5, 0.0 ) );
	const char *pszFmt = luaL_optstring( L, 6, "%.3f" );
	const bool bChanged = ImGui::DragFloat( pszLabel, &flVal, flSpeed, flMin, flMax, pszFmt );
	lua_pushboolean( L, bChanged ? 1 : 0 );
	lua_pushnumber( L, flVal );
	return 2;
}

static int Lua_ImGui_InputText( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	const char *pszCurrent = luaL_optstring( L, 2, "" );
	int nBufSize = static_cast<int>( luaL_optinteger( L, 3, 256 ) );
	nBufSize = clamp( nBufSize, 16, 4096 );

	CUtlVector<char> buf;
	buf.SetCount( nBufSize );
	V_strncpy( buf.Base(), pszCurrent, nBufSize );

	const bool bChanged = ImGui::InputText( pszLabel, buf.Base(), static_cast<size_t>( nBufSize ) );
	lua_pushboolean( L, bChanged ? 1 : 0 );
	lua_pushstring( L, buf.Base() );
	return 2;
}

static int Lua_ImGui_ColorEdit3( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	float col[3] =
	{
		static_cast<float>( luaL_checknumber( L, 2 ) ),
		static_cast<float>( luaL_checknumber( L, 3 ) ),
		static_cast<float>( luaL_checknumber( L, 4 ) )
	};
	const bool bChanged = ImGui::ColorEdit3( pszLabel, col );
	lua_pushboolean( L, bChanged ? 1 : 0 );
	lua_pushnumber( L, col[0] );
	lua_pushnumber( L, col[1] );
	lua_pushnumber( L, col[2] );
	return 4;
}

static int Lua_ImGui_ColorEdit4( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	float col[4] =
	{
		static_cast<float>( luaL_checknumber( L, 2 ) ),
		static_cast<float>( luaL_checknumber( L, 3 ) ),
		static_cast<float>( luaL_checknumber( L, 4 ) ),
		static_cast<float>( luaL_checknumber( L, 5 ) )
	};
	const bool bChanged = ImGui::ColorEdit4( pszLabel, col );
	lua_pushboolean( L, bChanged ? 1 : 0 );
	lua_pushnumber( L, col[0] );
	lua_pushnumber( L, col[1] );
	lua_pushnumber( L, col[2] );
	lua_pushnumber( L, col[3] );
	return 5;
}

static int Lua_ImGui_Combo( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	int nCurrentZeroBased = static_cast<int>( luaL_checkinteger( L, 2 ) ) - 1;
	luaL_checktype( L, 3, LUA_TTABLE );

	const int nCount = static_cast<int>( lua_objlen( L, 3 ) );
	CUtlVector<const char *> items;
	items.EnsureCapacity( nCount );
	for ( int i = 1; i <= nCount; ++i )
	{
		lua_rawgeti( L, 3, i );
		const char *pszItem = lua_tostring( L, -1 );
		items.AddToTail( pszItem ? pszItem : "" );
		lua_pop( L, 1 );
	}

	if ( nCount == 0 )
	{
		lua_pushboolean( L, 0 );
		lua_pushinteger( L, 1 );
		return 2;
	}

	nCurrentZeroBased = clamp( nCurrentZeroBased, 0, nCount - 1 );
	const bool bChanged = ImGui::Combo( pszLabel, &nCurrentZeroBased, items.Base(), items.Count() );
	lua_pushboolean( L, bChanged ? 1 : 0 );
	lua_pushinteger( L, nCurrentZeroBased + 1 );
	return 2;
}

static int Lua_ImGui_ProgressBar( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const float flFraction = static_cast<float>( luaL_checknumber( L, 1 ) );
	const float w = static_cast<float>( luaL_optnumber( L, 2, -FLT_MIN ) );
	const float h = static_cast<float>( luaL_optnumber( L, 3, 0.0 ) );
	const char *pszOverlay = luaL_optstring( L, 4, NULL );
	ImGui::ProgressBar( flFraction, ImVec2( w, h ), pszOverlay );
	return 0;
}

static int Lua_ImGui_CollapsingHeader( lua_State *L )
{
	CheckImGuiFrameActive( L );
	const char *pszLabel = luaL_checkstring( L, 1 );
	const ImGuiTreeNodeFlags flags = static_cast<ImGuiTreeNodeFlags>( luaL_optinteger( L, 2, 0 ) );
	lua_pushboolean( L, ImGui::CollapsingHeader( pszLabel, flags ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_TreeNode( lua_State *L )
{
	CheckImGuiFrameActive( L );
	lua_pushboolean( L, ImGui::TreeNode( luaL_checkstring( L, 1 ) ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_TreePop( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::TreePop();
	return 0;
}

static int Lua_ImGui_BeginTabBar( lua_State *L )
{
	CheckImGuiFrameActive( L );
	lua_pushboolean( L, ImGui::BeginTabBar( luaL_checkstring( L, 1 ) ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_EndTabBar( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::EndTabBar();
	return 0;
}

static int Lua_ImGui_BeginTabItem( lua_State *L )
{
	CheckImGuiFrameActive( L );
	lua_pushboolean( L, ImGui::BeginTabItem( luaL_checkstring( L, 1 ) ) ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_EndTabItem( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::EndTabItem();
	return 0;
}

static int Lua_ImGui_PushItemWidth( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::PushItemWidth( static_cast<float>( luaL_checknumber( L, 1 ) ) );
	return 0;
}

static int Lua_ImGui_PopItemWidth( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::PopItemWidth();
	return 0;
}

static int Lua_ImGui_IsItemHovered( lua_State *L )
{
	CheckImGuiFrameActive( L );
	lua_pushboolean( L, ImGui::IsItemHovered() ? 1 : 0 );
	return 1;
}

static int Lua_ImGui_SetTooltip( lua_State *L )
{
	CheckImGuiFrameActive( L );
	ImGui::SetTooltip( "%s", luaL_checkstring( L, 1 ) );
	return 0;
}

static void PushIntField( lua_State *L, const char *pszKey, int nVal )
{
	lua_pushinteger( L, nVal );
	lua_setfield( L, -2, pszKey );
}

void CKinetraImGui::RegisterLuaBindings( CKinetraLuaState &lua )
{
	lua_State *L = lua.GetState();
	if ( !L )
		return;

	m_pBoundLuaState = L;

	static const luaL_Reg s_ImGuiFuncs[] =
	{
		{ "AddRenderCallback",		Lua_ImGui_AddRenderCallback },
		{ "RemoveRenderCallback",	Lua_ImGui_RemoveRenderCallback },
		{ "OnRender",				Lua_ImGui_AddRenderCallback },
		{ "SetCursorEnabled",		Lua_ImGui_SetCursorEnabled },
		{ "IsCursorEnabled",		Lua_ImGui_IsCursorEnabled },
		{ "IsReady",				Lua_ImGui_IsReady },
		{ "WantCaptureMouse",		Lua_ImGui_WantCaptureMouse },
		{ "WantCaptureKeyboard",	Lua_ImGui_WantCaptureKeyboard },
		{ "GetDisplaySize",			Lua_ImGui_GetDisplaySize },
		{ "ShowDemoWindow",			Lua_ImGui_ShowDemoWindow },
		{ "SetNextWindowPos",		Lua_ImGui_SetNextWindowPos },
		{ "SetNextWindowSize",		Lua_ImGui_SetNextWindowSize },
		{ "SetNextWindowBgAlpha",	Lua_ImGui_SetNextWindowBgAlpha },
		{ "Begin",					Lua_ImGui_Begin },
		{ "End",					Lua_ImGui_End },
		{ "BeginChild",				Lua_ImGui_BeginChild },
		{ "EndChild",				Lua_ImGui_EndChild },
		{ "Text",					Lua_ImGui_Text },
		{ "TextColored",			Lua_ImGui_TextColored },
		{ "TextWrapped",			Lua_ImGui_TextWrapped },
		{ "BulletText",				Lua_ImGui_BulletText },
		{ "Separator",				Lua_ImGui_Separator },
		{ "SeparatorText",			Lua_ImGui_SeparatorText },
		{ "SameLine",				Lua_ImGui_SameLine },
		{ "Spacing",				Lua_ImGui_Spacing },
		{ "Indent",					Lua_ImGui_Indent },
		{ "Unindent",				Lua_ImGui_Unindent },
		{ "Button",					Lua_ImGui_Button },
		{ "SmallButton",			Lua_ImGui_SmallButton },
		{ "Checkbox",				Lua_ImGui_Checkbox },
		{ "SliderFloat",			Lua_ImGui_SliderFloat },
		{ "SliderInt",				Lua_ImGui_SliderInt },
		{ "DragFloat",				Lua_ImGui_DragFloat },
		{ "InputText",				Lua_ImGui_InputText },
		{ "ColorEdit3",				Lua_ImGui_ColorEdit3 },
		{ "ColorEdit4",				Lua_ImGui_ColorEdit4 },
		{ "Combo",					Lua_ImGui_Combo },
		{ "ProgressBar",			Lua_ImGui_ProgressBar },
		{ "CollapsingHeader",		Lua_ImGui_CollapsingHeader },
		{ "TreeNode",				Lua_ImGui_TreeNode },
		{ "TreePop",				Lua_ImGui_TreePop },
		{ "BeginTabBar",			Lua_ImGui_BeginTabBar },
		{ "EndTabBar",				Lua_ImGui_EndTabBar },
		{ "BeginTabItem",			Lua_ImGui_BeginTabItem },
		{ "EndTabItem",				Lua_ImGui_EndTabItem },
		{ "PushItemWidth",			Lua_ImGui_PushItemWidth },
		{ "PopItemWidth",			Lua_ImGui_PopItemWidth },
		{ "IsItemHovered",			Lua_ImGui_IsItemHovered },
		{ "SetTooltip",				Lua_ImGui_SetTooltip },
		{ NULL, NULL }
	};

	lua_getglobal( L, "kinetra" );
	if ( lua_istable( L, -1 ) )
	{
		lua_newtable( L );
		luaL_register( L, NULL, s_ImGuiFuncs );

		lua_newtable( L );
		PushIntField( L, "None", ImGuiWindowFlags_None );
		PushIntField( L, "NoTitleBar", ImGuiWindowFlags_NoTitleBar );
		PushIntField( L, "NoResize", ImGuiWindowFlags_NoResize );
		PushIntField( L, "NoMove", ImGuiWindowFlags_NoMove );
		PushIntField( L, "NoScrollbar", ImGuiWindowFlags_NoScrollbar );
		PushIntField( L, "NoCollapse", ImGuiWindowFlags_NoCollapse );
		PushIntField( L, "AlwaysAutoResize", ImGuiWindowFlags_AlwaysAutoResize );
		PushIntField( L, "NoBackground", ImGuiWindowFlags_NoBackground );
		PushIntField( L, "NoInputs", ImGuiWindowFlags_NoInputs );
		PushIntField( L, "MenuBar", ImGuiWindowFlags_MenuBar );
		lua_setfield( L, -2, "WindowFlags" );

		lua_newtable( L );
		PushIntField( L, "Always", ImGuiCond_Always );
		PushIntField( L, "Once", ImGuiCond_Once );
		PushIntField( L, "FirstUseEver", ImGuiCond_FirstUseEver );
		PushIntField( L, "Appearing", ImGuiCond_Appearing );
		lua_setfield( L, -2, "Cond" );

		lua_setfield( L, -2, "imgui" );
	}
	lua_pop( L, 1 );
}

//-----------------------------------------------------------------------------
// Core ImGui Menu (Mods / Editor / Exported Functions / Lua Eval)
//-----------------------------------------------------------------------------

static bool LoadModFileIntoBuffer( const char *pszPath, char *pBuf, int nBufSize )
{
	pBuf[0] = '\0';
	if ( !filesystem || !pszPath || !pszPath[0] )
		return false;

	FileHandle_t fh = filesystem->Open( pszPath, "rb", "MOD" );
	if ( fh == FILESYSTEM_INVALID_HANDLE )
		return false;

	const unsigned int nSize = filesystem->Size( fh );
	const int nToRead = min( static_cast<int>( nSize ), nBufSize - 1 );
	if ( nToRead > 0 )
	{
		filesystem->Read( pBuf, nToRead, fh );
	}
	pBuf[nToRead] = '\0';
	filesystem->Close( fh );
	return true;
}

static bool SaveBufferToModFile( const char *pszPath, const char *pBuf )
{
	if ( !filesystem || !pszPath || !pszPath[0] || !pBuf )
		return false;

	FileHandle_t fh = filesystem->Open( pszPath, "wb", "MOD_WRITE" );
	if ( fh == FILESYSTEM_INVALID_HANDLE )
		return false;

	const int nLen = V_strlen( pBuf );
	if ( nLen > 0 )
	{
		filesystem->Write( pBuf, nLen, fh );
	}
	filesystem->Close( fh );
	return true;
}

void CKinetraImGui::RenderCoreMenu()
{
	ImGui::SetNextWindowSize( ImVec2( 760, 500 ), ImGuiCond_FirstUseEver );
	ImGui::SetNextWindowPos( ImVec2( 80, 60 ), ImGuiCond_FirstUseEver );

	if ( !ImGui::Begin( "Kinetra Manager (F9 to Toggle)", NULL, ImGuiWindowFlags_NoTitleBar ) )
	{
		ImGui::End();
		return;
	}
	if ( ImGui::Button( "X" ) )
	{
		SetMenuOpen( false );
	}
	ImGui::Separator();

	if ( ImGui::BeginTabBar( "KinetraCoreTabs" ) )
	{
		// ---------------------------------------------------------------------
		// Tab 1: Mods (Run / Stop / Reload)
		// ---------------------------------------------------------------------
		if ( ImGui::BeginTabItem( "Mods" ) )
		{
			CKinetraModManager &modMgr = KinetraLuaClient().GetModManager();
			const CUtlVector<KinetraModEntry_t *> &mods = modMgr.GetLoadedMods();

			if ( ImGui::Button( "Reload All Mods" ) )
			{
				modMgr.ReloadMods( "core-menu" );
				if ( engine && engine->IsConnected() )
				{
					engine->ServerCmd( "sv_lua_reload" );
				}
			}
			ImGui::SameLine();
			ImGui::Text( "%d / %d mod(s) running", modMgr.GetLoadedModCount(), mods.Count() );
			ImGui::Separator();

			if ( ImGui::BeginTable( "ModsTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable ) )
			{
				ImGui::TableSetupColumn( "Mod", ImGuiTableColumnFlags_WidthStretch );
				ImGui::TableSetupColumn( "Type", ImGuiTableColumnFlags_WidthFixed, 80.0f );
				ImGui::TableSetupColumn( "Status", ImGuiTableColumnFlags_WidthFixed, 90.0f );
				ImGui::TableSetupColumn( "Action", ImGuiTableColumnFlags_WidthFixed, 80.0f );
				ImGui::TableHeadersRow();

				for ( int i = 0; i < mods.Count(); ++i )
				{
					const KinetraModEntry_t *pMod = mods[i];
					ImGui::TableNextRow();
					ImGui::PushID( i );

					ImGui::TableSetColumnIndex( 0 );
					ImGui::TextUnformatted( pMod->name.Get() );

					ImGui::TableSetColumnIndex( 1 );
					ImGui::TextUnformatted( pMod->bIsDirectory ? "Folder" : "File" );

					ImGui::TableSetColumnIndex( 2 );
					if ( pMod->bEnabled )
					{
						ImGui::TextColored( ImVec4( 0.4f, 0.9f, 0.5f, 1.0f ), "Running" );
					}
					else
					{
						ImGui::TextColored( ImVec4( 0.7f, 0.7f, 0.7f, 1.0f ), "Stopped" );
					}

					ImGui::TableSetColumnIndex( 3 );
					if ( ImGui::SmallButton( pMod->bEnabled ? "Stop" : "Run" ) )
					{
						modMgr.SetModEnabled( pMod->name.Get(), !pMod->bEnabled );
						modMgr.ReloadMods( "mod-toggle" );
					}

					ImGui::PopID();
				}

				ImGui::EndTable();
			}

			ImGui::EndTabItem();
		}

		// ---------------------------------------------------------------------
		// Tab 2: Mod Editor (Simple In-Game Text Editor)
		// ---------------------------------------------------------------------
		if ( ImGui::BeginTabItem( "Mod Editor" ) )
		{
			static char s_szEditorBuf[65536] = "";
			static char s_szSelectedFile[MAX_PATH] = "";
			static char s_szEditorStatus[128] = "";

			CKinetraModManager &modMgr = KinetraLuaClient().GetModManager();
			const CUtlVector<KinetraWatchedFile_t> &files = modMgr.GetWatchedFiles();

			if ( files.Count() > 0 && s_szSelectedFile[0] == '\0' )
			{
				V_strncpy( s_szSelectedFile, files[0].path.Get(), sizeof( s_szSelectedFile ) );
				LoadModFileIntoBuffer( s_szSelectedFile, s_szEditorBuf, sizeof( s_szEditorBuf ) );
			}

			ImGui::SetNextItemWidth( 340.0f );
			if ( ImGui::BeginCombo( "File", s_szSelectedFile[0] ? s_szSelectedFile : "<no .lua files in mods/>" ) )
			{
				for ( int i = 0; i < files.Count(); ++i )
				{
					const char *pszPath = files[i].path.Get();
					const bool bSelected = ( V_stricmp( s_szSelectedFile, pszPath ) == 0 );
					if ( ImGui::Selectable( pszPath, bSelected ) )
					{
						V_strncpy( s_szSelectedFile, pszPath, sizeof( s_szSelectedFile ) );
						LoadModFileIntoBuffer( s_szSelectedFile, s_szEditorBuf, sizeof( s_szEditorBuf ) );
						s_szEditorStatus[0] = '\0';
					}
					if ( bSelected )
					{
						ImGui::SetItemDefaultFocus();
					}
				}
				ImGui::EndCombo();
			}

			ImGui::SameLine();
			if ( ImGui::Button( "Save & Reload" ) && s_szSelectedFile[0] )
			{
				if ( SaveBufferToModFile( s_szSelectedFile, s_szEditorBuf ) )
				{
					modMgr.ReloadMods( "editor-save" );
					V_snprintf( s_szEditorStatus, sizeof( s_szEditorStatus ), "Saved %s", s_szSelectedFile );
				}
				else
				{
					V_snprintf( s_szEditorStatus, sizeof( s_szEditorStatus ), "Failed to save %s", s_szSelectedFile );
				}
			}

			ImGui::SameLine();
			if ( ImGui::Button( "Revert" ) && s_szSelectedFile[0] )
			{
				LoadModFileIntoBuffer( s_szSelectedFile, s_szEditorBuf, sizeof( s_szEditorBuf ) );
				V_snprintf( s_szEditorStatus, sizeof( s_szEditorStatus ), "Reverted %s", s_szSelectedFile );
			}

			if ( s_szEditorStatus[0] )
			{
				ImGui::SameLine();
				ImGui::TextDisabled( "%s", s_szEditorStatus );
			}

			ImGui::InputTextMultiline( "##ModEditorSource", s_szEditorBuf, sizeof( s_szEditorBuf ),
				ImVec2( -1.0f, -1.0f ), ImGuiInputTextFlags_AllowTabInput );

			ImGui::EndTabItem();
		}

		// ---------------------------------------------------------------------
		// Tab 3: Exported Functions (Categorized Collapsing Headers)
		// ---------------------------------------------------------------------
		if ( ImGui::BeginTabItem( "Exported Functions" ) )
		{
			struct ExportedFuncEntry_t
			{
				const char *pszName;
				const char *pszRealm;
				const char *pszDesc;
			};

			struct ExportedFuncCategory_t
			{
				const char *pszCategory;
				const ExportedFuncEntry_t *pEntries;
				int nCount;
			};

			static const ExportedFuncEntry_t s_CoreTools[] =
			{
				{ "kinetra.Echo('msg', r, g, b)", "Client", "Write Message to the Game Console" },
				{ "kinetra.CenterPrint('msg', r, g, b)", "Client", "Write Message to the Game Center Screen" },
				{ "kinetra.ChatPrint('msg')", "Client", "Write Message to the Game Chat" },
				{ "kinetra.GetLocalPlayerName()", "Client", "Return's Local Player's Name" },
				{ "kinetra.SetHudElementActive('element', 1)", "Client", "Enable or Disable a Hud Element" },
				{ "kinetra.SharedLog('msg')", "Shared", "Write Message from the realm (Client/Shared/Server) shared is default." },
				{ "kinetra.IsClient()", "Shared", "Returns true if the lua is running on client." },
				{ "kinetra.GetRealm()", "Shared", "Returns which realm running this lua." },
				{ "kinetra.IsServer()", "Shared", "Returns true if the lua is running on server." },
				{ "kinetra.GetTime()", "Shared", "Returns the game time." },
				{ "kinetra.GetTickCount()", "Shared", "Returns the game's tick count." },
				{ "kinetra.GetModCount()", "Shared", "Returns the loaded mod count." },
				{ "kinetra.SharedClamp(val, min, max)", "Shared", "Clamps a number between the given minimum and maximum bounds (swaps them automatically if min > max)" },
				{ "kinetra.SharedCRC32('longstring')", "Shared", "Computes and returns the 32-bit CRC32 checksum of the provided string." },
				{ "kinetra.GetEngineInfo()", "Shared", "Returns the engine info as table." },
				{ "kinetra.ServerLog('msg')", "Server", "Logs a structured message to server console & log file." },
				{ "kinetra.GetEntityCount()", "Server", "Returns the current number of active server entities." },
				{ "kinetra.GetMaxPlayers()", "Server", "Returns max player slots configured on the server." },
				{ "kinetra.BroadcastChat('msg')", "Server", "Broadcasts a chat message to all connected players." },
			};

			static const ExportedFuncEntry_t s_Engine013[] =
			{
				{ "kinetra.GetIntersectingSurfaces(modelPtr, x, y, z, radius, onlyVisible, [maxInfos])", "Client", "Get BSP surfaces intersecting a sphere" },
				{ "kinetra.GetLightForPoint(x, y, z, clamp)", "Client", "Sample direct lighting at a world point" },
				{ "kinetra.TraceLineMaterialAndLighting(sx, sy, sz, ex, ey, ez)", "Client", "Trace ray and return material and lighting" },
				{ "kinetra.ParseFile(data, token, maxLen)", "Client", "Parse next token from buffer" },
				{ "kinetra.CopyLocalFile(src, dst)", "Client", "Copy a local game file" },
				{ "kinetra.GetScreenSize()", "Client", "Get viewport width and height" },
				{ "kinetra.ServerCmd('cmd', reliable)", "Client", "Send command string to server" },
				{ "kinetra.ClientCmd('cmd')", "Client", "Put command in command buffer" },
				{ "kinetra.GetPlayerInfo(entNum)", "Client", "Get player metadata table by entity index" },
				{ "kinetra.GetPlayerForUserID(userID)", "Client", "Resolve entity index from user ID" },
				{ "kinetra.TextMessageGet('name')", "Client", "Lookup localized client text message" },
				{ "kinetra.Con_IsVisible()", "Client", "Check if console is visible" },
				{ "kinetra.GetLocalPlayer()", "Client", "Get local player entity index" },
				{ "kinetra.LoadModel('path', isProp)", "Client", "Load and return model metadata" },
				{ "kinetra.Time()", "Client", "Get current client engine time" },
				{ "kinetra.GetLastTimeStamp()", "Client", "Get last network timestamp" },
				{ "kinetra.GetSentence(audioSourcePtr)", "Client", "Get sentence pointer for audio source" },
				{ "kinetra.GetSentenceLength(audioSourcePtr)", "Client", "Get sentence duration in seconds" },
				{ "kinetra.IsStreaming(audioSourcePtr)", "Client", "Check if audio source is streaming" },
				{ "kinetra.GetViewAngles()", "Client", "Get current view pitch, yaw, roll" },
				{ "kinetra.SetViewAngles(pitch, yaw, [roll])", "Client", "Set current view angles" },
				{ "kinetra.GetMaxClients()", "Client", "Get maximum client slots" },
				{ "kinetra.Key_LookupBinding('binding')", "Client", "Find key name bound to command" },
				{ "kinetra.Key_BindingForKey(buttonCode)", "Client", "Find command bound to button code" },
				{ "kinetra.StartKeyTrapMode()", "Client", "Start capturing next pressed key" },
				{ "kinetra.CheckDoneKeyTrapping()", "Client", "Poll whether key trapping finished" },
				{ "kinetra.IsInGame()", "Client", "Check if local client is in a map" },
				{ "kinetra.IsConnected()", "Client", "Check if client is connected to server" },
				{ "kinetra.IsDrawingLoadingImage()", "Client", "Check if loading screen is drawn" },
				{ "kinetra.Con_NPrintf(pos, 'text')", "Client", "Print line in right-edge notify area" },
				{ "kinetra.Con_NXPrintf(infoTable, 'text')", "Client", "Print colored notify line with TTL" },
				{ "kinetra.IsBoxVisible(minX, minY, minZ, maxX, maxY, maxZ)", "Client", "Check if AABB is inside view frustum" },
				{ "kinetra.IsBoxInViewCluster(minX, minY, minZ, maxX, maxY, maxZ)", "Client", "Check if AABB shares view PVS cluster" },
				{ "kinetra.CullBox(minX, minY, minZ, maxX, maxY, maxZ)", "Client", "Check if AABB should be frustum-culled" },
				{ "kinetra.Sound_ExtraUpdate()", "Client", "Pump audio mixer during long frames" },
				{ "kinetra.GetGameDirectory()", "Client", "Get active mod directory name" },
				{ "kinetra.WorldToScreenMatrix()", "Client", "Get world-to-screen 4x4 matrix" },
				{ "kinetra.WorldToViewMatrix()", "Client", "Get world-to-view 4x4 matrix" },
				{ "kinetra.GameLumpVersion(lumpId)", "Client", "Get BSP game lump version" },
				{ "kinetra.GameLumpSize(lumpId)", "Client", "Get BSP game lump byte size" },
				{ "kinetra.LoadGameLump(lumpId, [maxBytes])", "Client", "Read BSP game lump into userdata buffer" },
				{ "kinetra.LevelLeafCount()", "Client", "Get BSP leaf count in current map" },
				{ "kinetra.GetBSPTreeQuery()", "Client", "Get ISpatialQuery interface pointer" },
				{ "kinetra.LinearToGamma(r, g, b)", "Client", "Convert linear RGB to gamma RGB" },
				{ "kinetra.LightStyleValue(style)", "Client", "Get current lightstyle scalar" },
				{ "kinetra.ComputeDynamicLighting(x, y, z, [nx, ny, nz])", "Client", "Compute dynamic light color at point" },
				{ "kinetra.GetAmbientLightColor()", "Client", "Get ambient light RGB color" },
				{ "kinetra.GetDXSupportLevel()", "Client", "Get DirectX support level" },
				{ "kinetra.SupportsHDR()", "Client", "Check if HDR rendering is supported" },
				{ "kinetra.Mat_Stub(matSysPtrOrNil)", "Client", "Replace engine material system pointer" },
				{ "kinetra.GetChapterName([maxLen])", "Client", "Get current map chapter name" },
				{ "kinetra.GetLevelName()", "Client", "Get current BSP map name" },
				{ "kinetra.GetLevelVersion()", "Client", "Get current BSP map version" },
			#if !defined( NO_VOICE )
				{ "kinetra.GetVoiceTweakAPI()", "Client", "Get voice tweak API pointer" },
			#endif
				{ "kinetra.EngineStats_BeginFrame()", "Client", "Begin engine frame stats collection" },
				{ "kinetra.EngineStats_EndFrame()", "Client", "End engine frame stats collection" },
				{ "kinetra.FireEvents()", "Client", "Flush queued temp entity events" },
				{ "kinetra.GetLeavesArea(leavesTable)", "Client", "Get shared area index for BSP leaves" },
				{ "kinetra.DoesBoxTouchAreaFrustum(minX, minY, minZ, maxX, maxY, maxZ, area)", "Client", "Check if AABB touches area frustum" },
				{ "kinetra.SetAudioState(audioStatePtr)", "Client", "Set listener audio state struct" },
				{ "kinetra.SentenceGroupPick(groupIdx, [bufLen])", "Client", "Pick random sentence from group" },
				{ "kinetra.SentenceGroupPickSequential(groupIdx, sentIdx, reset, [bufLen])", "Client", "Pick sequential sentence from group" },
				{ "kinetra.SentenceIndexFromName('name')", "Client", "Resolve sentence index by name" },
				{ "kinetra.SentenceNameFromIndex(idx)", "Client", "Resolve sentence name by index" },
				{ "kinetra.SentenceGroupIndexFromName('name')", "Client", "Resolve sentence group index by name" },
				{ "kinetra.SentenceGroupNameFromIndex(idx)", "Client", "Resolve sentence group name by index" },
				{ "kinetra.SentenceLength(idx)", "Client", "Get sentence length in seconds" },
				{ "kinetra.ComputeLighting(x, y, z, clamp, [nx, ny, nz])", "Client", "Compute lighting and box side colors" },
				{ "kinetra.ActivateOccluder(idx, active)", "Client", "Toggle BSP occluder state" },
				{ "kinetra.IsOccluded(minX, minY, minZ, maxX, maxY, maxZ)", "Client", "Check if AABB is occluded" },
				{ "kinetra.SaveAllocMemory(num, size)", "Client", "Allocate memory from save pool" },
				{ "kinetra.SaveFreeMemory(ptr)", "Client", "Free memory in save pool" },
				{ "kinetra.GetNetChannelInfo()", "Client", "Get client INetChannelInfo pointer" },
				{ "kinetra.DebugDrawPhysCollide(collidePtr, matPtr, xformPtr, r, g, b, a)", "Client", "Debug-draw physics collision mesh" },
				{ "kinetra.CheckPoint('name')", "Client", "Record debug checkpoint marker" },
				{ "kinetra.DrawPortals()", "Client", "Draw BSP portals if enabled" },
				{ "kinetra.IsPlayingDemo()", "Client", "Check if demo playback is active" },
				{ "kinetra.IsRecordingDemo()", "Client", "Check if demo recording is active" },
				{ "kinetra.IsPlayingTimeDemo()", "Client", "Check if timedemo playback is active" },
				{ "kinetra.GetDemoRecordingTick()", "Client", "Get current demo recording tick" },
				{ "kinetra.GetDemoPlaybackTick()", "Client", "Get current demo playback tick" },
				{ "kinetra.GetDemoPlaybackStartTick()", "Client", "Get demo playback start tick" },
				{ "kinetra.GetDemoPlaybackTotalTicks()", "Client", "Get total ticks in playing demo" },
				{ "kinetra.IsPaused()", "Client", "Check if game is paused" },
				{ "kinetra.IsTakingScreenshot()", "Client", "Check if screenshot is in progress" },
				{ "kinetra.IsHLTV()", "Client", "Check if connected to HLTV" },
				{ "kinetra.IsLevelMainMenuBackground()", "Client", "Check if map is menu background" },
				{ "kinetra.IsInEditMode()", "Client", "Check if engine is in edit mode" },
				{ "kinetra.IsHammerRunning()", "Client", "Check if Hammer editor is running" },
				{ "kinetra.ExecuteClientCmd('cmd')", "Client", "Execute console command immediately" },
				{ "kinetra.MapHasHDRLighting()", "Client", "Check if map has HDR lighting data" },
				{ "kinetra.GetAppID()", "Client", "Get Steam application ID" },
				{ "kinetra.IsLowViolence()", "Client", "Check if low-violence mode is active" },
				{ "kinetra.IsSaveInProgress()", "Client", "Check if save game is in progress" },
				{ "kinetra.IsSkippingPlayback()", "Client", "Check if demo playback is skipping" },
				{ "kinetra.IsLoadingDemo()", "Client", "Check if a demo is loading" },
				{ "kinetra.IsPlayingDemoALocallyRecordedDemo()", "Client", "Check if playing local/SourceTV demo" },
				{ "kinetra.GetDemoPlaybackTimeScale()", "Client", "Get demo playback timescale" },
				{ "kinetra.GetMainMenuBackgroundName()", "Client", "Get main menu background map name" },
				{ "kinetra.GetVideoModes()", "Client", "Get video mode count and pointer" },
				{ "kinetra.SetOcclusionParameters(paramsPtr)", "Client", "Set occlusion system parameters" },
				{ "kinetra.GetUILanguage()", "Client", "Get active UI language name" },
				{ "kinetra.IsSkyboxVisibleFromPoint(x, y, z)", "Client", "Check skybox visibility from point" },
				{ "kinetra.GetMapEntitiesString()", "Client", "Get raw BSP entity lump string" },
				{ "kinetra.GetScreenAspectRatio()", "Client", "Get viewport width/height ratio" },
				{ "kinetra.REMOVED_SteamRefreshLogin('pwd', secure)", "Client", "Removed SDK stub (returns false)" },
				{ "kinetra.REMOVED_SteamProcessCall()", "Client", "Removed SDK stub (returns false)" },
				{ "kinetra.GetEngineBuildNumber()", "Client", "Get engine build number" },
				{ "kinetra.GetProductVersionString()", "Client", "Get mod product version string" },
				{ "kinetra.GrabPreColorCorrectedFrame(x, y, w, h)", "Client", "Capture pre-color-corrected viewport" },
				{ "kinetra.GetLightForPointFast(x, y, z, clamp)", "Client", "Fast uncached leaf ambient lookup" },
				{ "kinetra.ClientCmd_Unrestricted('cmd')", "Client", "Run unrestricted console command" },
				{ "kinetra.SetRestrictServerCommands(restrict)", "Client", "Toggle server command restrictions" },
				{ "kinetra.SetRestrictClientCommands(restrict)", "Client", "Toggle client command restrictions" },
				{ "kinetra.SetOverlayBindProxy(id, proxyPtr)", "Client", "Bind material proxy to overlay" },
				{ "kinetra.CopyFrameBufferToMaterial('matName')", "Client", "Copy framebuffer into target material" },
				{ "kinetra.ChangeTeam('teamName')", "Client", "Request team change" },
				{ "kinetra.ReadConfiguration([readDefault])", "Client", "Reload user config from disk" },
				{ "kinetra.SetAchievementMgr(mgrPtrOrNil)", "Client", "Set client achievement manager" },
				{ "kinetra.GetAchievementMgr()", "Client", "Get client achievement manager pointer" },
				{ "kinetra.MapLoadFailed()", "Client", "Check if map load failed" },
				{ "kinetra.SetMapLoadFailed(state)", "Client", "Set map load failure flag" },
				{ "kinetra.GetMostRecentSaveGame()", "Client", "Get most recent save game path" },
				{ "kinetra.SetMostRecentSaveGame('filename')", "Client", "Set most recent save game path" },
				{ "kinetra.StartXboxExitingProcess()", "Client", "Start console exit cleanup process" },
				{ "kinetra.OnStorageDeviceAttached()", "Client", "Notify storage device attached" },
				{ "kinetra.OnStorageDeviceDetached()", "Client", "Notify storage device detached" },
				{ "kinetra.ResetDemoInterpolation()", "Client", "Reset demo playback interpolation" },
				{ "kinetra.SetGamestatsData(dataPtrOrNil)", "Client", "Set client gamestats container" },
				{ "kinetra.GetGamestatsData()", "Client", "Get client gamestats container pointer" },
#if defined( USE_SDL )
				{ "kinetra.GetMouseDelta([ignoreNext])", "Client", "Get SDL mouse delta offsets" },
#endif
				{ "kinetra.ServerCmdKeyValues(kvPtr)", "Client", "Send KeyValues command to server" },
				{ "kinetra.Key_LookupBindingExact('binding')", "Client", "Find key keeping leading '+' binding" },
				{ "kinetra.AddPhonemeFile('file')", "Client", "Register phoneme data file" },
				{ "kinetra.GetPausedExpireTime()", "Client", "Get pause expiration timestamp" },
				{ "kinetra.StartDemoRecording('file', [folder])", "Client", "Start recording a demo file" },
				{ "kinetra.StopDemoRecording()", "Client", "Stop active demo recording" },
				{ "kinetra.TakeScreenshot('file', [folder])", "Client", "Capture screenshot to file" },
			};

			static const ExportedFuncEntry_t s_Engine[] =
			{
				{ "kinetra.GetProtocolVersion()", "Client", "Get network protocol version" },
				{ "kinetra.IsWindowedMode()", "Client", "Check if running in windowed mode" },
				{ "kinetra.FlashWindow()", "Client", "Flash OS window taskbar button" },
				{ "kinetra.GetClientVersion()", "Client", "Get client version from steam.inf" },
				{ "kinetra.IsActiveApp()", "Client", "Check if game window is focused" },
				{ "kinetra.DisconnectInternal()", "Client", "Trigger internal client disconnect" },
				{ "kinetra.GetInstancesRunningCount()", "Client", "Get running game instance count" },
				{ "kinetra.SetRichPresenceConnect('override'|nil)", "Client", "Set rich presence connect string" },
			};

			static const ExportedFuncEntry_t s_DiscordRPC[] =
			{
				{ "kinetra.discord.Init(appId [, autoReg, steamId])", "Client", "Initialize Discord Rich Presence" },
				{ "kinetra.discord.Shutdown()", "Client", "Shut down Discord RPC connection" },
				{ "kinetra.discord.IsInitialized()", "Client", "Returns true if Discord RPC is initialized" },
				{ "kinetra.discord.IsConnected()", "Client", "Returns true if connected to Discord client" },
				{ "kinetra.discord.RunCallbacks()", "Client", "Process pending Discord RPC callbacks" },
				{ "kinetra.discord.SetPresence(tbl)", "Client", "Update Rich Presence (state, details, timestamps, images, party, secrets)" },
				{ "kinetra.discord.ClearPresence()", "Client", "Clear current Rich Presence" },
				{ "kinetra.discord.GetUser()", "Client", "Returns { userId, username, discriminator, avatar } or nil" },
			};

			static const ExportedFuncEntry_t s_ImGui[] =
			{
				{ "kinetra.imgui.AddRenderCallback(id, fn)", "Client", "Register a per-frame ImGui render callback (alias: OnRender)" },
				{ "kinetra.imgui.RemoveRenderCallback(id)", "Client", "Remove a registered ImGui render callback" },
				{ "kinetra.imgui.SetCursorEnabled(enabled)", "Client", "Enable/disable interactive ImGui cursor" },
				{ "kinetra.imgui.IsCursorEnabled()", "Client", "Returns true if ImGui cursor is active" },
				{ "kinetra.imgui.IsReady()", "Client", "Returns true once DX9/Win32 ImGui backend is ready" },
				{ "kinetra.imgui.WantCaptureMouse()", "Client", "Returns true if ImGui is capturing mouse input" },
				{ "kinetra.imgui.WantCaptureKeyboard()", "Client", "Returns true if ImGui is capturing keyboard input" },
				{ "kinetra.imgui.GetDisplaySize()", "Client", "Returns display width, height" },
				{ "kinetra.imgui.ShowDemoWindow([open])", "Client", "Show Dear ImGui demo window; returns open" },
				{ "kinetra.imgui.SetNextWindowPos(x, y [, cond, px, py])", "Client", "Set next window position" },
				{ "kinetra.imgui.SetNextWindowSize(w, h [, cond])", "Client", "Set next window size" },
				{ "kinetra.imgui.SetNextWindowBgAlpha(alpha)", "Client", "Set next window background alpha" },
				{ "kinetra.imgui.Begin(title [, open, flags])", "Client", "Begin window; returns visible, open" },
				{ "kinetra.imgui.End()", "Client", "End current window" },
				{ "kinetra.imgui.BeginChild(id [, w, h, border, flags])", "Client", "Begin child region; returns visible" },
				{ "kinetra.imgui.EndChild()", "Client", "End child region" },
				{ "kinetra.imgui.Text(text)", "Client", "Draw plain text" },
				{ "kinetra.imgui.TextColored(r, g, b, a, text)", "Client", "Draw colored text (0..1 RGBA)" },
				{ "kinetra.imgui.TextWrapped(text)", "Client", "Draw word-wrapped text" },
				{ "kinetra.imgui.BulletText(text)", "Client", "Draw bulleted text" },
				{ "kinetra.imgui.Separator()", "Client", "Draw horizontal separator" },
				{ "kinetra.imgui.SeparatorText(label)", "Client", "Draw labeled separator" },
				{ "kinetra.imgui.SameLine([offset, spacing])", "Client", "Place next widget on same line" },
				{ "kinetra.imgui.Spacing()", "Client", "Add vertical spacing" },
				{ "kinetra.imgui.Indent([width]) / Unindent([width])", "Client", "Adjust horizontal indentation" },
				{ "kinetra.imgui.Button(label [, w, h])", "Client", "Draw button; returns clicked" },
				{ "kinetra.imgui.SmallButton(label)", "Client", "Draw compact button; returns clicked" },
				{ "kinetra.imgui.Checkbox(label, val)", "Client", "Draw checkbox; returns changed, newVal" },
				{ "kinetra.imgui.SliderFloat(label, val, min, max [, fmt])", "Client", "Draw float slider; returns changed, newVal" },
				{ "kinetra.imgui.SliderInt(label, val, min, max [, fmt])", "Client", "Draw int slider; returns changed, newVal" },
				{ "kinetra.imgui.DragFloat(label, val [, spd, min, max, fmt])", "Client", "Draw float drag; returns changed, newVal" },
				{ "kinetra.imgui.InputText(label, text [, maxLen])", "Client", "Draw text input; returns changed, newText" },
				{ "kinetra.imgui.ColorEdit3(label, r, g, b)", "Client", "Draw RGB color editor; returns changed, r, g, b" },
				{ "kinetra.imgui.ColorEdit4(label, r, g, b, a)", "Client", "Draw RGBA color editor; returns changed, r, g, b, a" },
				{ "kinetra.imgui.Combo(label, idx, items)", "Client", "Draw dropdown (1-based idx); returns changed, newIdx" },
				{ "kinetra.imgui.ProgressBar(frac [, w, h, overlay])", "Client", "Draw progress bar" },
				{ "kinetra.imgui.CollapsingHeader(label [, flags])", "Client", "Draw collapsing header; returns open" },
				{ "kinetra.imgui.TreeNode(label) / TreePop()", "Client", "Draw tree node; returns open" },
				{ "kinetra.imgui.BeginTabBar(id) / EndTabBar()", "Client", "Begin/end tab bar" },
				{ "kinetra.imgui.BeginTabItem(label) / EndTabItem()", "Client", "Begin/end tab item" },
				{ "kinetra.imgui.PushItemWidth(w) / PopItemWidth()", "Client", "Set item width" },
				{ "kinetra.imgui.IsItemHovered() / SetTooltip(text)", "Client", "Check hover state and show tooltip" },
			};

			static const ExportedFuncEntry_t s_DeathNotice[] =
			{
				{ "kinetra.AddDeathNotice(attacker, victim, 'weapon')", "Client", "Adding Kill on Killfeed" },
				{ "kinetra.PurgeDeathNotices()", "Client", "Deleting all Kills in Killfeed" },
				{ "kinetra.DisableDeathNotice()", "Client", "Disabling Killfeed Element" },
			};

			static const ExportedFuncEntry_t s_ThirdPerson[] =
			{
				{ "kinetra.GetFinalCameraOffset()", "Client", "Get final third-person camera offset vector" },
				{ "kinetra.GetDistanceFraction()", "Client", "Get lerped third-person distance and up fractions" },
				{ "kinetra.SetThirdPerson(enabled)", "Client", "Toggle third-person camera mode" },
			};

			static const ExportedFuncCategory_t s_Categories[] =
			{
				{ "Core Tools (Uncategorized)", s_CoreTools, ARRAYSIZE(s_CoreTools) },
				{ "IVEngineClient013 (cdll_int.h)", s_Engine013, ARRAYSIZE(s_Engine013) },
				{ "IVEngineClient (cdll_int.h)", s_Engine, ARRAYSIZE(s_Engine) },
				{ "Discord Rich Presence (kinetra_discord_rpc.cpp)", s_DiscordRPC, ARRAYSIZE(s_DiscordRPC) },
				{ "Dear ImGui (kinetra_imgui.cpp)", s_ImGui, ARRAYSIZE(s_ImGui) },
				{ "CHudDeathNotice (hud_deathnotice.cpp)", s_DeathNotice, ARRAYSIZE(s_DeathNotice) },
				{ "ThirdPerson (cam_thirdperson.cpp)", s_ThirdPerson, ARRAYSIZE(s_ThirdPerson) },
			};

			for ( int c = 0; c < ARRAYSIZE( s_Categories ); ++c )
			{
				const ExportedFuncCategory_t &cat = s_Categories[c];
				if ( ImGui::CollapsingHeader( cat.pszCategory ) )
				{
					ImGui::PushID( c );
					if ( ImGui::BeginTable( "ExportedFuncsTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable ) )
					{
						ImGui::TableSetupColumn( "Function", ImGuiTableColumnFlags_WidthFixed, 260.0f );
						ImGui::TableSetupColumn( "Realm", ImGuiTableColumnFlags_WidthFixed, 70.0f );
						ImGui::TableSetupColumn( "Description", ImGuiTableColumnFlags_WidthStretch );
						ImGui::TableHeadersRow();

						for ( int i = 0; i < cat.nCount; ++i )
						{
							ImGui::TableNextRow();
							ImGui::TableSetColumnIndex( 0 );
							ImGui::TextUnformatted( cat.pEntries[i].pszName );
							ImGui::TableSetColumnIndex( 1 );
							ImGui::TextUnformatted( cat.pEntries[i].pszRealm );
							ImGui::TableSetColumnIndex( 2 );
							ImGui::TextUnformatted( cat.pEntries[i].pszDesc );
						}

						ImGui::EndTable();
					}
					ImGui::PopID();
				}
			}

			ImGui::EndTabItem();
		}

		// ---------------------------------------------------------------------
		// Tab 4: Lua Eval
		// ---------------------------------------------------------------------
		if ( ImGui::BeginTabItem( "Lua Eval" ) )
		{
			static char s_szEvalBuf[16384] = "kinetra.Log(\"Hello from Lua Eval!\")";
			static int s_nEvalRealm = 0; // 0 = Client, 1 = Server
			static char s_szEvalStatus[256] = "";

			ImGui::RadioButton( "Client", &s_nEvalRealm, 0 );
			ImGui::SameLine();
			ImGui::RadioButton( "Server", &s_nEvalRealm, 1 );
			ImGui::SameLine();

			const bool bRunClicked = ImGui::Button( "Run" );
			ImGui::SameLine();
			ImGui::TextDisabled( "(Ctrl+Enter)" );

			ImGui::InputTextMultiline( "##LuaEvalCode", s_szEvalBuf, sizeof( s_szEvalBuf ),
				ImVec2( -1.0f, -32.0f ), ImGuiInputTextFlags_AllowTabInput );

			const bool bCtrlEnter = ImGui::IsItemFocused() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed( ImGuiKey_Enter, false );
			if ( ( bRunClicked || bCtrlEnter ) && s_szEvalBuf[0] )
			{
				if ( s_nEvalRealm == 0 )
				{
					const bool bOk = KinetraLuaClient().GetModManager().GetLuaState().ExecuteString( s_szEvalBuf, "imgui_eval" );
					V_snprintf( s_szEvalStatus, sizeof( s_szEvalStatus ), bOk ? "Client eval succeeded (see console)." : "Client eval failed (see console)." );
				}
				else
				{
					if ( engine && engine->IsConnected() )
					{
						CUtlString cmd;
						cmd.Format( "sv_lua_run %s", s_szEvalBuf );
						engine->ServerCmd( cmd.Get() );
						V_snprintf( s_szEvalStatus, sizeof( s_szEvalStatus ), "Sent sv_lua_run to server (see console)." );
					}
					else
					{
						V_snprintf( s_szEvalStatus, sizeof( s_szEvalStatus ), "Not connected to a server." );
					}
				}
			}

			if ( s_szEvalStatus[0] )
			{
				ImGui::TextUnformatted( s_szEvalStatus );
			}

			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
	}

	ImGui::End();
}

CON_COMMAND( kinetra_manager_wnd, "Opens the Kinetra Manager Window." )
{
	g_KinetraImGui.SetMenuOpen( true );
}

CON_COMMAND( cl_imgui_toggle_cursor, "Toggles the interactive Dear ImGui cursor." )
{
	g_KinetraImGui.SetCursorEnabled( !g_KinetraImGui.IsCursorEnabled() );
	Msg( "[Kinetra/ImGui] Cursor capture %s.\n", g_KinetraImGui.IsCursorEnabled() ? "enabled" : "disabled" );
}
