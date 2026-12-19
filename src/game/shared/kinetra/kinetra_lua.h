//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Shared LuaJIT state wrapper and cross-realm C++ exports.
//
//=============================================================================//

#ifndef KINETRA_LUA_H
#define KINETRA_LUA_H

#ifdef _WIN32
#pragma once
#endif

struct lua_State;
typedef int (*lua_CFunction)( lua_State *L );

enum KinetraLuaRealm_t
{
	KINETRA_REALM_CLIENT = 0,
	KINETRA_REALM_SERVER = 1,
};

//-----------------------------------------------------------------------------
// Purpose: Wraps a LuaJIT lua_State for either Client or Server realm and
//          registers shared Kinetra C++ bindings available on both sides.
//-----------------------------------------------------------------------------
class CKinetraLuaState
{
public:
	CKinetraLuaState();
	~CKinetraLuaState();

	bool				Init( KinetraLuaRealm_t eRealm );
	void				Shutdown();

	bool				IsValid() const { return m_pState != NULL; }
	lua_State			*GetState() const { return m_pState; }
	KinetraLuaRealm_t	GetRealm() const { return m_eRealm; }
	const char			*GetRealmName() const;

	void				SetLoadedModCount( int nCount ) { m_nLoadedModCount = nCount; }
	int					GetLoadedModCount() const { return m_nLoadedModCount; }

	bool				ExecuteString( const char *pszCode, const char *pszChunkName = "chunk" );
	bool				ExecuteFile( const char *pszModRelativePath );

	void				RegisterGlobalFunction( const char *pszName, lua_CFunction fn );
	void				RegisterKinetraFunction( const char *pszName, lua_CFunction fn );
	void				AppendPackagePath( const char *pszAbsolutePathPattern );

	static void			FormatLuaArgs( lua_State *L, int nStartArg, CUtlString &out );

private:
	void				RegisterSharedExports();
	static int			ErrorTracebackHandler( lua_State *L );

	lua_State			*m_pState;
	KinetraLuaRealm_t	m_eRealm;
	int					m_nLoadedModCount;
};

#endif // KINETRA_LUA_H
