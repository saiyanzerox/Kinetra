//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Dear ImGui DX9/Win32 hook, thread-safe renderer, and LuaJIT API.
//
//=============================================================================//

#ifndef KINETRA_IMGUI_H
#define KINETRA_IMGUI_H

#ifdef _WIN32
#pragma once
#endif

class CKinetraLuaState;
struct lua_State;
struct IDirect3DDevice9;
typedef struct _D3DPRESENT_PARAMETERS_ D3DPRESENT_PARAMETERS;

//-----------------------------------------------------------------------------
// Purpose: Manages Dear ImGui context, DX9 EndScene/Reset hooks, Win32 input,
//          thread-safe draw-data snapshots, and LuaJIT widget bindings.
//-----------------------------------------------------------------------------
class CKinetraImGui
{
public:
	CKinetraImGui();
	~CKinetraImGui();

	bool		Init();
	void		Shutdown();

	// Called on the main client thread once per frame to run ImGui + Lua callbacks.
	void		RenderMainThreadFrame();

	// Lua callback management (main thread only).
	void		RegisterLuaBindings( CKinetraLuaState &lua );
	void		ClearLuaCallbacks();

	void		SetCursorEnabled( bool bEnabled );
	bool		IsCursorEnabled() const { return m_bCursorEnabled; }

	void		SetMenuOpen( bool bOpen );
	bool		IsMenuOpen() const { return m_bMenuOpen; }

	bool		IsReady() const { return m_bDx9Initialized; }

	// Internal DX9 hook entrypoints (called on DX9 render thread).
	void		OnDx9EndScene( IDirect3DDevice9 *pDevice );
	long		OnDx9Reset( IDirect3DDevice9 *pDevice, D3DPRESENT_PARAMETERS *pParams );

private:
	bool		InstallDx9Hooks();
	void		RemoveDx9Hooks();
	void		UpdateCursorState();
	void		InvokeLuaRenderCallbacks();
	void		RenderCoreMenu();
	void		PublishDrawDataSnapshot();

	friend int	Lua_ImGui_AddRenderCallback( lua_State *L );
	friend int	Lua_ImGui_RemoveRenderCallback( lua_State *L );
	friend int	Lua_ImGui_SetCursorEnabled( lua_State *L );
	friend int	Lua_ImGui_IsCursorEnabled( lua_State *L );

	bool		m_bInitialized;
	bool		m_bHooksInstalled;
	volatile bool m_bDx9Initialized;
	volatile bool m_bShuttingDown;
	bool		m_bCursorEnabled;
	bool		m_bMenuOpen;
	bool		m_bAppliedDeactivateMouse;
	bool		m_bActivatedPauseMenu;
	int			m_nLastFrameCount;

	lua_State	*m_pBoundLuaState;
};

CKinetraImGui &KinetraImGui();

#endif // KINETRA_IMGUI_H
