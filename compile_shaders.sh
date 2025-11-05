#!/bin/sh

slangc shader.slang -target spirv -profile spirv_1_0 -emit-spirv-via-glsl -entry vs_main -stage vertex -o shader.vert.spv

slangc shader.slang -target spirv -profile spirv_1_0 -emit-spirv-via-glsl -entry fs_main -stage fragment -o shader.frag.spv