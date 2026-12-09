# ctfconvert, ctfmerge and ctfdump for a Linux build host, so the kernel can carry its CTF
cmake_minimum_required(VERSION 3.20)
project(pd_dtrace_ctf_host C CXX)
function(suppress_all_warnings t)
  target_compile_options(${t} PRIVATE -w)
endfunction()
add_subdirectory(.. dtrace_ctf)
# the tools pick their Darwin header layout on __APPLE__, the libraries must not
foreach(t host_ctfconvert host_ctfdump host_ctfmerge)
  target_compile_options(${t} PRIVATE $<$<COMPILE_LANGUAGE:C>:-D__APPLE__>)
endforeach()
