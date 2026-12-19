//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Shared LuaJIT state wrapper and cross-realm C++ exports.
//
//=============================================================================//

#include "cbase.h"
#include "kinetra_lua.h"
#include "filesystem.h"
#include "tier1/checksum_crc.h"
#include "tier1/utlbuffer.h"

#include "lua.hpp"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

static const char *KINETRA_LUA_STATE_REGISTRY_KEY = "KinetraLuaStatePtr";

static CKinetraLuaState *GetKinetraLuaFromState( lua_State *L )
{
	lua_getfield( L, LUA_REGISTRYINDEX, KINETRA_LUA_STATE_REGISTRY_KEY );
	CKinetraLuaState *pInstance = static_cast<CKinetraLuaState *>( lua_touserdata( L, -1 ) );
	lua_pop( L, 1 );
	return pInstance;
}

//-----------------------------------------------------------------------------
// Shared C++ -> Lua exports (available in both Client and Server states)
//-----------------------------------------------------------------------------

void CKinetraLuaState::FormatLuaArgs( lua_State *L, int nStartArg, CUtlString &out )
{
	out.Clear();
	const int nArgs = lua_gettop( L );
	lua_getglobal( L, "tostring" );
	const bool bHasToString = lua_isfunction( L, -1 );
	if ( !bHasToString )
	{
		lua_pop( L, 1 );
	}

	for ( int i = nStartArg; i <= nArgs; ++i )
	{
		if ( i > nStartArg )
		{
			out += "\t";
		}

		if ( bHasToString )
		{
			lua_pushvalue( L, -1 );
			lua_pushvalue( L, i );
			if ( lua_pcall( L, 1, 1, 0 ) == 0 )
			{
				const char *pszPart = lua_tostring( L, -1 );
				if ( pszPart )
				{
					out += pszPart;
				}
			}
			lua_pop( L, 1 );
		}
		else
		{
			const char *pszPart = lua_tostring( L, i );
			out += pszPart ? pszPart : luaL_typename( L, i );
		}
	}

	if ( bHasToString )
	{
		lua_pop( L, 1 );
	}
}

static int Lua_Shared_Log( lua_State *L )
{
	CKinetraLuaState *pLua = GetKinetraLuaFromState( L );
	const char *pszRealm = pLua ? pLua->GetRealmName() : "Shared";

	CUtlString msg;
	CKinetraLuaState::FormatLuaArgs( L, 1, msg );

	Msg( "[Kinetra/%s] %s\n", pszRealm, msg.Get() );
	return 0;
}

static int Lua_Shared_GetRealm( lua_State *L )
{
	CKinetraLuaState *pLua = GetKinetraLuaFromState( L );
	lua_pushstring( L, ( pLua && pLua->GetRealm() == KINETRA_REALM_SERVER ) ? "server" : "client" );
	return 1;
}

static int Lua_Shared_IsClient( lua_State *L )
{
	CKinetraLuaState *pLua = GetKinetraLuaFromState( L );
	lua_pushboolean( L, ( pLua && pLua->GetRealm() == KINETRA_REALM_CLIENT ) ? 1 : 0 );
	return 1;
}

static int Lua_Shared_IsServer( lua_State *L )
{
	CKinetraLuaState *pLua = GetKinetraLuaFromState( L );
	lua_pushboolean( L, ( pLua && pLua->GetRealm() == KINETRA_REALM_SERVER ) ? 1 : 0 );
	return 1;
}

static int Lua_Shared_GetTime( lua_State *L )
{
	lua_pushnumber( L, gpGlobals ? gpGlobals->curtime : 0.0f );
	return 1;
}

static int Lua_Shared_GetTickCount( lua_State *L )
{
	lua_pushinteger( L, gpGlobals ? gpGlobals->tickcount : 0 );
	return 1;
}

static int Lua_Shared_GetModCount( lua_State *L )
{
	CKinetraLuaState *pLua = GetKinetraLuaFromState( L );
	lua_pushinteger( L, pLua ? pLua->GetLoadedModCount() : 0 );
	return 1;
}

static int Lua_Shared_Clamp( lua_State *L )
{
	double flVal = luaL_checknumber( L, 1 );
	double flMin = luaL_checknumber( L, 2 );
	double flMax = luaL_checknumber( L, 3 );
	if ( flMin > flMax )
	{
		double flTmp = flMin;
		flMin = flMax;
		flMax = flTmp;
	}
	lua_pushnumber( L, clamp( flVal, flMin, flMax ) );
	return 1;
}

static int Lua_Shared_CRC32( lua_State *L )
{
	size_t nLen = 0;
	const char *pszInput = luaL_checklstring( L, 1, &nLen );
	CRC32_t crc = CRC32_ProcessSingleBuffer( pszInput, static_cast<int>( nLen ) );
	lua_pushnumber( L, static_cast<lua_Number>( crc ) );
	return 1;
}

static int Lua_Shared_GetEngineInfo( lua_State *L )
{
	CKinetraLuaState *pLua = GetKinetraLuaFromState( L );
	lua_newtable( L );
	lua_pushstring( L, "Kinetra" );
	lua_setfield( L, -2, "game" );
	lua_pushstring( L, LUAJIT_VERSION );
	lua_setfield( L, -2, "luajit" );
	lua_pushstring( L, ( pLua && pLua->GetRealm() == KINETRA_REALM_SERVER ) ? "server" : "client" );
	lua_setfield( L, -2, "realm" );
#if defined( _WIN64 )
	lua_pushstring( L, "x64" );
#else
	lua_pushstring( L, "win32" );
#endif
	lua_setfield( L, -2, "arch" );
	return 1;
}

//-----------------------------------------------------------------------------
// CKinetraLuaState implementation
//-----------------------------------------------------------------------------

CKinetraLuaState::CKinetraLuaState()
	: m_pState( NULL )
	, m_eRealm( KINETRA_REALM_CLIENT )
	, m_nLoadedModCount( 0 )
{
}

CKinetraLuaState::~CKinetraLuaState()
{
	Shutdown();
}

const char *CKinetraLuaState::GetRealmName() const
{
	return ( m_eRealm == KINETRA_REALM_SERVER ) ? "Server" : "Client";
}

bool CKinetraLuaState::Init( KinetraLuaRealm_t eRealm )
{
	Shutdown();

	m_eRealm = eRealm;
	m_nLoadedModCount = 0;

	m_pState = luaL_newstate();
	if ( !m_pState )
	{
		Warning( "[Kinetra/%s] Failed to allocate LuaJIT state.\n", GetRealmName() );
		return false;
	}

	luaL_openlibs( m_pState );

	// Store back-pointer in registry for C closures.
	lua_pushlightuserdata( m_pState, this );
	lua_setfield( m_pState, LUA_REGISTRYINDEX, KINETRA_LUA_STATE_REGISTRY_KEY );

	// Create global `kinetra` namespace table.
	lua_newtable( m_pState );
	lua_setglobal( m_pState, "kinetra" );

	RegisterSharedExports();
	return true;
}

void CKinetraLuaState::Shutdown()
{
	if ( m_pState )
	{
		lua_close( m_pState );
		m_pState = NULL;
	}
	m_nLoadedModCount = 0;
}

void CKinetraLuaState::RegisterSharedExports()
{
	// Override global print to route cleanly through Source console Msg().
	RegisterGlobalFunction( "print", Lua_Shared_Log );
	RegisterKinetraFunction( "SharedLog", Lua_Shared_Log );
	RegisterKinetraFunction( "GetRealm", Lua_Shared_GetRealm );
	RegisterKinetraFunction( "IsClient", Lua_Shared_IsClient );
	RegisterKinetraFunction( "IsServer", Lua_Shared_IsServer );
	RegisterKinetraFunction( "GetTime", Lua_Shared_GetTime );
	RegisterKinetraFunction( "GetTickCount", Lua_Shared_GetTickCount );
	RegisterKinetraFunction( "GetModCount", Lua_Shared_GetModCount );
	RegisterKinetraFunction( "SharedClamp", Lua_Shared_Clamp );
	RegisterKinetraFunction( "SharedCRC32", Lua_Shared_CRC32 );
	RegisterKinetraFunction( "GetEngineInfo", Lua_Shared_GetEngineInfo );
}

void CKinetraLuaState::RegisterGlobalFunction( const char *pszName, lua_CFunction fn )
{
	if ( !m_pState || !pszName || !fn )
		return;

	lua_pushcfunction( m_pState, fn );
	lua_setglobal( m_pState, pszName );
}

void CKinetraLuaState::RegisterKinetraFunction( const char *pszName, lua_CFunction fn )
{
	if ( !m_pState || !pszName || !fn )
		return;

	lua_getglobal( m_pState, "kinetra" );
	if ( !lua_istable( m_pState, -1 ) )
	{
		lua_pop( m_pState, 1 );
		lua_newtable( m_pState );
		lua_pushvalue( m_pState, -1 );
		lua_setglobal( m_pState, "kinetra" );
	}

	lua_pushcfunction( m_pState, fn );
	lua_setfield( m_pState, -2, pszName );
	lua_pop( m_pState, 1 );
}

void CKinetraLuaState::AppendPackagePath( const char *pszAbsolutePathPattern )
{
	if ( !m_pState || !pszAbsolutePathPattern || !pszAbsolutePathPattern[0] )
		return;

	lua_getglobal( m_pState, "package" );
	if ( lua_istable( m_pState, -1 ) )
	{
		lua_getfield( m_pState, -1, "path" );
		const char *pszCurrent = lua_tostring( m_pState, -1 );
		CUtlString newPath;
		if ( pszCurrent && pszCurrent[0] )
		{
			newPath.Format( "%s;%s", pszCurrent, pszAbsolutePathPattern );
		}
		else
		{
			newPath = pszAbsolutePathPattern;
		}
		lua_pop( m_pState, 1 );

		lua_pushstring( m_pState, newPath.Get() );
		lua_setfield( m_pState, -2, "path" );
	}
	lua_pop( m_pState, 1 );
}

int CKinetraLuaState::ErrorTracebackHandler( lua_State *L )
{
	const char *pszMsg = lua_tostring( L, 1 );
	if ( !pszMsg )
	{
		if ( luaL_callmeta( L, 1, "__tostring" ) && lua_type( L, -1 ) == LUA_TSTRING )
		{
			return 1;
		}
		pszMsg = "(error object is not a string)";
	}

	luaL_traceback( L, L, pszMsg, 1 );
	return 1;
}

bool CKinetraLuaState::ExecuteString( const char *pszCode, const char *pszChunkName )
{
	if ( !m_pState || !pszCode )
		return false;

	const int nErrFuncIndex = lua_gettop( m_pState ) + 1;
	lua_pushcfunction( m_pState, ErrorTracebackHandler );

	int nStatus = luaL_loadbuffer( m_pState, pszCode, V_strlen( pszCode ), pszChunkName ? pszChunkName : "chunk" );
	if ( nStatus != 0 )
	{
		// Try evaluating as a REPL expression (`return <code>`) before reporting a compile error.
		CUtlString exprCode;
		exprCode.Format( "return %s", pszCode );
		if ( luaL_loadbuffer( m_pState, exprCode.Get(), exprCode.Length(), pszChunkName ? pszChunkName : "chunk" ) == 0 )
		{
			lua_remove( m_pState, -2 ); // remove original compile error
			nStatus = 0;
		}
		else
		{
			lua_pop( m_pState, 1 ); // pop expression error, keep original error
		}
	}

	if ( nStatus != 0 )
	{
		Warning( "[Kinetra/%s] Lua compile error: %s\n", GetRealmName(), lua_tostring( m_pState, -1 ) );
		lua_pop( m_pState, 2 );
		return false;
	}

	nStatus = lua_pcall( m_pState, 0, LUA_MULTRET, nErrFuncIndex );
	if ( nStatus != 0 )
	{
		Warning( "[Kinetra/%s] Lua runtime error: %s\n", GetRealmName(), lua_tostring( m_pState, -1 ) );
		lua_pop( m_pState, 2 );
		return false;
	}

	if ( lua_gettop( m_pState ) > nErrFuncIndex )
	{
		CUtlString retOut;
		FormatLuaArgs( m_pState, nErrFuncIndex + 1, retOut );
		Msg( "[Kinetra/%s] => %s\n", GetRealmName(), retOut.Get() );
	}

	lua_settop( m_pState, nErrFuncIndex - 1 );
	return true;
}

bool CKinetraLuaState::ExecuteFile( const char *pszModRelativePath )
{
	if ( !m_pState || !pszModRelativePath || !pszModRelativePath[0] || !filesystem )
		return false;

	FileHandle_t fh = filesystem->Open( pszModRelativePath, "rb", "MOD" );
	if ( fh == FILESYSTEM_INVALID_HANDLE )
	{
		Warning( "[Kinetra/%s] Unable to open Lua script: %s\n", GetRealmName(), pszModRelativePath );
		return false;
	}

	const unsigned int nSize = filesystem->Size( fh );
	CUtlBuffer buf( 0, static_cast<int>( nSize ) + 1, CUtlBuffer::TEXT_BUFFER );
	if ( nSize > 0 )
	{
		buf.EnsureCapacity( static_cast<int>( nSize ) + 1 );
		void *pDest = buf.Base();
		const int nBytesRead = filesystem->Read( pDest, static_cast<int>( nSize ), fh );
		buf.SeekPut( CUtlBuffer::SEEK_HEAD, nBytesRead );
	}
	filesystem->Close( fh );

	const char *pData = static_cast<const char *>( buf.Base() );
	int nLen = buf.TellPut();

	// Strip UTF-8 BOM if present.
	if ( nLen >= 3 &&
		static_cast<unsigned char>( pData[0] ) == 0xEF &&
		static_cast<unsigned char>( pData[1] ) == 0xBB &&
		static_cast<unsigned char>( pData[2] ) == 0xBF )
	{
		pData += 3;
		nLen -= 3;
	}

	char szChunkName[MAX_PATH + 2];
	V_snprintf( szChunkName, sizeof( szChunkName ), "@%s", pszModRelativePath );

	const int nErrFuncIndex = lua_gettop( m_pState ) + 1;
	lua_pushcfunction( m_pState, ErrorTracebackHandler );

	int nStatus = luaL_loadbuffer( m_pState, pData, static_cast<size_t>( nLen ), szChunkName );
	if ( nStatus != 0 )
	{
		Warning( "[Kinetra/%s] Lua compile error (%s): %s\n", GetRealmName(), pszModRelativePath, lua_tostring( m_pState, -1 ) );
		lua_pop( m_pState, 2 );
		return false;
	}

	nStatus = lua_pcall( m_pState, 0, LUA_MULTRET, nErrFuncIndex );
	if ( nStatus != 0 )
	{
		Warning( "[Kinetra/%s] Lua runtime error (%s): %s\n", GetRealmName(), pszModRelativePath, lua_tostring( m_pState, -1 ) );
		lua_pop( m_pState, 2 );
		return false;
	}

	lua_settop( m_pState, nErrFuncIndex - 1 );
	return true;
}
