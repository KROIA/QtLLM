## description: Simple library to create log files and UI based logging systems

function(dep LIBRARY_MACRO_NAME SHARED_LIB STATIC_LIB STATIC_PROFILE_LIB INCLUDE_PATHS)
    # Define the git repository and tag to download from
    set(LIB_NAME Logger)
    set(LIB_MACRO_NAME LOGGER_LIBRARY_AVAILABLE)
    set(GIT_REPO https://github.com/KROIA/Logger.git)
    set(GIT_TAG 6a434371ba563bb7f554c4eb45c3c7388d6992d5)  # clm-frozen: main
	set(NO_EXAMPLES True)	
	set(NO_UNITTESTS True)
	set(ADDITIONAL_INCLUDE_PATHS )

	downloadStandardLibrary()
endfunction()

dep(DEPENDENCY_NAME_MACRO 
    DEPENDENCIES_FOR_SHARED_LIB 
    DEPENDENCIES_FOR_STATIC_LIB 
    DEPENDENCIES_FOR_STATIC_PROFILE_LIB 
    DEPENDENCIES_INCLUDE_PATHS)