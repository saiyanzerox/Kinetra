//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Server-side LuaJIT game system, exports, and console commands.
//
//=============================================================================//

#include "cbase.h"
#include "kinetra_lua_server.h"
#include "entitylist.h"

#include "lua.hpp"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

static ConVar sv_lua_autoreload( "sv_lua_autoreload", "1", FCVAR_ARCHIVE, "Automatically hot-reload Kinetra server Lua mods when files in mods/ change." );

static CKinetraLuaServerSystem g_KinetraLuaServerSystem;

CKinetraLuaServerSystem &KinetraLuaServer()
{
	return g_KinetraLuaServerSystem;
}

//-----------------------------------------------------------------------------
// Server C++ -> Lua sample exports
//-----------------------------------------------------------------------------

// Sample Server function #1: Logs a structured message to server console & log file.
static int Lua_Server_Log( lua_State *L )
{
	const char *pszMessage = luaL_checkstring( L, 1 );
	ConColorMsg( Color( 255, 200, 90, 255 ), "[Kinetra/ServerLog] %s\n", pszMessage );
	UTIL_LogPrintf( "[Kinetra/Lua] %s\n", pszMessage );
	return 0;
}

// Sample Server function #2: Returns the current number of active server entities.
static int Lua_Server_GetEntityCount( lua_State *L )
{
	lua_pushinteger( L, gEntList.NumberOfEntities() );
	return 1;
}

// Sample Server function #3: Returns max player slots configured on the server.
static int Lua_Server_GetMaxPlayers( lua_State *L )
{
	lua_pushinteger( L, gpGlobals ? gpGlobals->maxClients : 0 );
	return 1;
}

// Sample Server function #4: Broadcasts a chat message to all connected players.
static int Lua_Server_BroadcastChat( lua_State *L )
{
	const char *pszMessage = luaL_checkstring( L, 1 );
	if ( gpGlobals && gpGlobals->maxClients > 0 )
	{
		UTIL_SayTextAll( pszMessage, NULL, true );
	}
	else
	{
		Msg( "[Kinetra/ServerBroadcast] %s\n", pszMessage );
	}
	return 0;
}

static void RegisterServerLuaExports( CKinetraLuaState &lua )
{
	lua.RegisterKinetraFunction( "ServerLog", Lua_Server_Log );
	lua.RegisterKinetraFunction( "GetEntityCount", Lua_Server_GetEntityCount );
	lua.RegisterKinetraFunction( "GetMaxPlayers", Lua_Server_GetMaxPlayers );
	lua.RegisterKinetraFunction( "BroadcastChat", Lua_Server_BroadcastChat );
}

//-----------------------------------------------------------------------------
// CKinetraLuaServerSystem implementation
//-----------------------------------------------------------------------------

CKinetraLuaServerSystem::CKinetraLuaServerSystem()
	: CAutoGameSystemPerFrame( "CKinetraLuaServerSystem" )
{
}

bool CKinetraLuaServerSystem::Init()
{
	m_ModManager.Init( KINETRA_REALM_SERVER, RegisterServerLuaExports );
	m_ModManager.ReloadMods( "server startup" );
	return true;
}

void CKinetraLuaServerSystem::Shutdown()
{
	m_ModManager.Shutdown();
}

void CKinetraLuaServerSystem::LevelInitPreEntity()
{
	if ( sv_lua_autoreload.GetBool() )
	{
		m_ModManager.CheckForHotReload( Plat_FloatTime(), true );
	}
}

void CKinetraLuaServerSystem::FrameUpdatePostEntityThink()
{
	if ( sv_lua_autoreload.GetBool() )
	{
		m_ModManager.CheckForHotReload( Plat_FloatTime() );
	}
}

int CKinetraLuaServerSystem::ReloadMods( const char *pszReason )
{
	return m_ModManager.ReloadMods( pszReason );
}

//-----------------------------------------------------------------------------
// Server Console Commands
//-----------------------------------------------------------------------------

CON_COMMAND( sv_lua_reload, "Reloads all Kinetra Lua mods on the server." )
{
	const int nCount = g_KinetraLuaServerSystem.ReloadMods( "console sv_lua_reload" );
	Msg( "[Kinetra/Server] Reloaded %d mod(s).\n", nCount );
}

CON_COMMAND( sv_lua_run, "Executes a Lua snippet in the server LuaJIT state." )
{
	if ( args.ArgC() < 2 )
	{
		Msg( "Usage: sv_lua_run <lua code>\n" );
		return;
	}

	g_KinetraLuaServerSystem.GetModManager().GetLuaState().ExecuteString( args.ArgS(), "sv_lua_run" );
}

CON_COMMAND( sv_lua_status, "Prints loaded Kinetra Lua mods on the server." )
{
	const CUtlVector<KinetraModEntry_t *> &mods = g_KinetraLuaServerSystem.GetModManager().GetLoadedMods();
	Msg( "[Kinetra/Server] %d mod(s) loaded:\n", mods.Count() );
	for ( int i = 0; i < mods.Count(); ++i )
	{
		Msg( "  %d. %s (%s)\n", i + 1, mods[i]->name.Get(), mods[i]->bIsDirectory ? "folder" : "file" );
	}
}
