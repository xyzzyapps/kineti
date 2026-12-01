#ifndef SHADER_H
#define SHADER_H

#include "gl_compat.h"
#include <string>

class Shader {
public:
    unsigned int ID;
    Shader(const std::string& vertexSource, const std::string& fragmentSource);
    void use();
    void setBool(const std::string &name, bool value) const;
    void setInt(const std::string &name, int value) const;
    void setFloat(const std::string &name, float value) const;
    void setVec3(const std::string &name, float x, float y, float z) const;
    void setMat4(const std::string &name, const float* mat) const;
};

#endif
