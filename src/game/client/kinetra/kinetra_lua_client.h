//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Client-side LuaJIT game system, exports, and console commands.
//
//=============================================================================//

#ifndef KINETRA_LUA_CLIENT_H
#define KINETRA_LUA_CLIENT_H

#ifdef _WIN32
#pragma once
#endif

#include "igamesystem.h"
#include "kinetra_mod_manager.h"

//-----------------------------------------------------------------------------
// Purpose: Manages the Client realm LuaJIT state and mod lifecycle.
//-----------------------------------------------------------------------------
class CKinetraLuaClientSystem : public CAutoGameSystemPerFrame
{
public:
	CKinetraLuaClientSystem();

	virtual char const	*Name() OVERRIDE { return "CKinetraLuaClientSystem"; }
	virtual bool		Init() OVERRIDE;
	virtual void		Shutdown() OVERRIDE;
	virtual void		Update( float frametime ) OVERRIDE;

	int					ReloadMods( const char *pszReason = "manual" );
	int					GetLoadedModCount() const { return m_ModManager.GetLoadedModCount(); }
	const CKinetraModManager &GetModManager() const { return m_ModManager; }
	CKinetraModManager	&GetModManager() { return m_ModManager; }

private:
	CKinetraModManager	m_ModManager;
};

CKinetraLuaClientSystem &KinetraLuaClient();

#endif // KINETRA_LUA_CLIENT_H
