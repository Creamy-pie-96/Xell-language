#include "Shader.hpp"
#include <glm/glm.hpp>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <filesystem>
#include <unordered_set>
#include <glad/glad.h>
#include <SDL3/SDL_video.h>
#define g_IsContextActive (SDL_GL_GetCurrentContext() != nullptr)

namespace HuntEngine {

static std::string PreprocessShaderFile(const std::string& filepath, std::unordered_set<std::string>& includedFiles) {
    std::filesystem::path currentPath(filepath);
    if (!std::filesystem::exists(currentPath)) {
        std::filesystem::path fallbackPath = std::filesystem::path("Utility/shader") / filepath;
        if (std::filesystem::exists(fallbackPath)) {
            currentPath = fallbackPath;
        } else {
            std::cerr << "SHADER::FILE_NOT_FOUND: " << filepath << std::endl;
            return "";
        }
    }

    std::string canonicalKey = std::filesystem::weakly_canonical(currentPath).string();
    if (includedFiles.find(canonicalKey) != includedFiles.end()) {
        return ""; // Include guard / #pragma once
    }

    std::ifstream file(currentPath);
    if (!file.is_open()) {
        std::cerr << "SHADER::FILE_OPEN_FAILED: " << currentPath << std::endl;
        return "";
    }

    std::filesystem::path parentDir = currentPath.parent_path();
    std::string line;
    std::stringstream outStream;
    int currentLine = 0;
    bool isPragmaOnce = false;

    while (std::getline(file, line)) {
        currentLine++;
        size_t firstNonSpace = line.find_first_not_of(" \t\r");
        std::string trimmed = (firstNonSpace != std::string::npos) ? line.substr(firstNonSpace) : "";

        if (trimmed.rfind("#pragma once", 0) == 0) {
            isPragmaOnce = true;
            includedFiles.insert(canonicalKey);
            outStream << "// " << line << "\n";
            continue;
        }

        if (trimmed.rfind("#include", 0) == 0) {
            size_t openQuote = trimmed.find_first_of("\"<");
            size_t closeQuote = std::string::npos;
            if (openQuote != std::string::npos) {
                char closeChar = (trimmed[openQuote] == '"') ? '"' : '>';
                closeQuote = trimmed.find(closeChar, openQuote + 1);
            }

            if (openQuote != std::string::npos && closeQuote != std::string::npos && closeQuote > openQuote + 1) {
                std::string incFilename = trimmed.substr(openQuote + 1, closeQuote - openQuote - 1);
                std::filesystem::path incPath = parentDir / incFilename;
                if (!std::filesystem::exists(incPath)) {
                    incPath = std::filesystem::path("Utility/shader") / incFilename;
                }

                std::string incContent = PreprocessShaderFile(incPath.string(), includedFiles);
                outStream << "// begin include: " << incFilename << "\n";
                outStream << "#line 1\n";
                outStream << incContent;
                if (!incContent.empty() && incContent.back() != '\n') {
                    outStream << "\n";
                }
                outStream << "// end include: " << incFilename << "\n";
                outStream << "#line " << (currentLine + 1) << "\n";
                continue;
            }
        }

        outStream << line << "\n";
    }

    if (isPragmaOnce) {
        includedFiles.insert(canonicalKey);
    }

    return outStream.str();
}

static std::string TrimWhitespace(std::string_view sv) {
    const size_t first = sv.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return "";
    }
    const size_t last = sv.find_last_not_of(" \t\r\n");
    return std::string(sv.substr(first, last - first + 1));
}

static std::string InjectDefines(const std::string& source, const std::vector<std::string>& defines) {
    if (defines.empty()) {
        return source;
    }

    std::ostringstream defineStream;
    bool hasAnyDefine = false;
    for (const std::string& rawDef : defines) {
        std::string def = TrimWhitespace(rawDef);
        if (def.empty()) {
            continue;
        }
        const size_t eqPos = def.find('=');
        if (eqPos != std::string::npos) {
            std::string name = TrimWhitespace(std::string_view(def).substr(0, eqPos));
            std::string val = TrimWhitespace(std::string_view(def).substr(eqPos + 1));
            if (name.empty()) {
                continue;
            }
            if (val.empty()) {
                defineStream << "#define " << name << "\n";
            } else {
                defineStream << "#define " << name << " " << val << "\n";
            }
        } else {
            defineStream << "#define " << def << " 1\n";
        }
        hasAnyDefine = true;
    }

    if (!hasAnyDefine) {
        return source;
    }

    size_t pos = 0;
    size_t insertPos = 0;
    int nextLineNumber = 1;
    bool foundVersion = false;
    bool needsLeadingNewline = false;
    int lineNum = 0;

    while (pos < source.size()) {
        lineNum++;
        const size_t lineEnd = source.find('\n', pos);
        const std::string_view lineView = (lineEnd == std::string::npos)
            ? std::string_view(source).substr(pos)
            : std::string_view(source).substr(pos, lineEnd - pos);

        const size_t firstNonWs = lineView.find_first_not_of(" \t\r");
        if (firstNonWs != std::string_view::npos) {
            const std::string_view trimmed = lineView.substr(firstNonWs);
            if (trimmed.rfind("#version", 0) == 0 &&
                (trimmed.size() == 8 || trimmed[8] == ' ' || trimmed[8] == '\t' || trimmed[8] == '\r')) {
                foundVersion = true;
                nextLineNumber = lineNum + 1;
                if (lineEnd != std::string::npos) {
                    insertPos = lineEnd + 1;
                } else {
                    insertPos = source.size();
                    needsLeadingNewline = true;
                }
                break;
            }
        }

        if (lineEnd == std::string::npos) {
            break;
        }
        pos = lineEnd + 1;
    }

    std::string result;
    const std::string defineBlock = defineStream.str();
    const std::string lineDirective = "#line " + std::to_string(nextLineNumber) + "\n";
    result.reserve(source.size() + defineBlock.size() + lineDirective.size() + 1);

    if (foundVersion) {
        result.append(source, 0, insertPos);
        if (needsLeadingNewline) {
            result.push_back('\n');
        }
        result.append(defineBlock);
        result.append(lineDirective);
        result.append(source, insertPos, source.size() - insertPos);
    } else {
        result.append(defineBlock);
        result.append(lineDirective);
        result.append(source);
    }

    return result;
}

Shader::Shader(const std::string& vertexShader, const std::string& fragmentShader, bool fromFile, const std::vector<std::string>& defines) {
    if (fromFile) {
        loadShader(vertexShader, fragmentShader, defines);
    } else {
        compileShaderSource(InjectDefines(vertexShader, defines), InjectDefines(fragmentShader, defines));
    }
}

std::shared_ptr<Shader> Shader::CreateCompute(const std::string& computeSource, bool fromFile, const std::vector<std::string>& defines) {
    return std::shared_ptr<Shader>(new Shader(computeSource, ComputeTag{}, fromFile, defines));
}

Shader::Shader(const std::string& computeSource, ComputeTag, bool fromFile, const std::vector<std::string>& defines)
    : m_IsCompute(true)
{
    std::string src;
    if (fromFile) {
        std::unordered_set<std::string> includedFiles;
        src = PreprocessShaderFile(computeSource, includedFiles);
        if (src.empty()) {
            std::cerr << "SHADER::FILE_NOT_SUCCESSFULLY_READ: " << computeSource << std::endl;
            m_Valid = false;
            return;
        }
    } else {
        src = computeSource;
    }

    const std::string finalSrc = InjectDefines(src, defines);
    GLuint compute = compileShader(GL_COMPUTE_SHADER, finalSrc.c_str(), "COMPUTE");
    id = glCreateProgram();
    glAttachShader(id, compute);
    glLinkProgram(id);
    GLint success;
    glGetProgramiv(id, GL_LINK_STATUS, &success);
    m_Valid = (success != 0);
    checkCompileErrors(id, "PROGRAM");
    glDeleteShader(compute);
}




Shader::~Shader() {
	if (g_IsContextActive && id != 0) glDeleteProgram(id);
}

Shader::Shader(Shader&& other) noexcept
	: id(other.id), m_Valid(other.m_Valid), m_IsCompute(other.m_IsCompute), m_UniformLocationCache(std::move(other.m_UniformLocationCache))
{
	other.id = 0;
	other.m_Valid = false;
}

Shader& Shader::operator=(Shader&& other) noexcept
{
	if (this != &other)
	{
		if (g_IsContextActive && id != 0) glDeleteProgram(id);
		id = other.id;
		m_Valid = other.m_Valid;
		m_IsCompute = other.m_IsCompute;
		m_UniformLocationCache = std::move(other.m_UniformLocationCache);
		
		other.id = 0;
		other.m_Valid = false;
	}
	return *this;
}



void Shader::use() {
	if (!m_Valid) {
		std::cerr << "ERROR: Attempted to use invalid shader program!" << std::endl;
		return;
	}
	glUseProgram(id);
}



void Shader::unuse() {
	glUseProgram(0);
}

void Shader::dispatchCompute(uint32_t num_groups_x, uint32_t num_groups_y, uint32_t num_groups_z, bool insertBarrier) const {
    if (!m_Valid || !m_IsCompute) {
        std::cerr << "ERROR: Attempted to dispatch invalid or non-compute shader!" << std::endl;
        return;
    }
    glDispatchCompute(num_groups_x, num_groups_y, num_groups_z);
    if (insertBarrier) {
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    }
}



GLint Shader::getUniformLocation(const std::string& name) const {
	if (m_UniformLocationCache.find(name) != m_UniformLocationCache.end()) {
		return m_UniformLocationCache[name];
	}
	GLint location = glGetUniformLocation(id, name.c_str());
	m_UniformLocationCache[name] = location;
	return location;
}

void Shader::setBool(const std::string& name, bool value) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform1i(id, getUniformLocation(name), (int)value);
}



void Shader::setInt(const std::string& name, int value) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform1i(id, getUniformLocation(name), value);
}



void Shader::setFloat(const std::string& name, float value) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform1f(id, getUniformLocation(name), value);
}


void Shader::setVec2(const std::string& name, float x, float y) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform2f(id, getUniformLocation(name), x, y);
}

void Shader::setVec2(const std::string& name, const glm::vec2& v) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform2fv(id, getUniformLocation(name), 1, &v[0]);
}

void Shader::setVec3(const std::string& name, float x, float y, float z) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform3f(id, getUniformLocation(name), x, y, z);
}



void Shader::setVec3(const std::string& name, const glm::vec3& v) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform3fv(id, getUniformLocation(name), 1, &v[0]);
}



void Shader::setVec4(const std::string& name, float x, float y, float z, float w) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform4f(id, getUniformLocation(name), x, y, z, w);
}



void Shader::setVec4(const std::string& name, const glm::vec4& v) const {
	if (!m_Valid || id == 0) return;
	glProgramUniform4fv(id, getUniformLocation(name), 1, &v[0]);
}



void Shader::setMat3(const std::string& name, const glm::mat3& mat) const {
	if (!m_Valid || id == 0) return;
	glProgramUniformMatrix3fv(id, getUniformLocation(name), 1, GL_FALSE, &mat[0][0]);
}



void Shader::setMat4(const std::string& name, const glm::mat4& mat) const {
	if (!m_Valid || id == 0) return;
	glProgramUniformMatrix4fv(id, getUniformLocation(name), 1, GL_FALSE, &mat[0][0]);
}



void Shader::bindUniformBlock(const std::string& name, uint32_t bindingPoint) const {
    if (!m_Valid || id == 0) return;
    GLuint blockIndex = glGetUniformBlockIndex(id, name.c_str());
    if (blockIndex != GL_INVALID_INDEX) {
        glUniformBlockBinding(id, blockIndex, bindingPoint);
    } else {
        std::cerr << "WARNING: Uniform block '" << name << "' not found in shader!" << std::endl;
    }
}



void Shader::loadShader(const std::string& vertexShaderPath, const std::string& fragmentShaderPath, const std::vector<std::string>& defines) {
	std::unordered_set<std::string> vIncludes;
	std::string vSrc = PreprocessShaderFile(vertexShaderPath, vIncludes);
	std::unordered_set<std::string> fIncludes;
	std::string fSrc = PreprocessShaderFile(fragmentShaderPath, fIncludes);

	if (vSrc.empty() || fSrc.empty()) {
		std::cerr << "SHADER::FILE_NOT_SUCCESSFULLY_READ: " << vertexShaderPath << " or " << fragmentShaderPath << std::endl;
		m_Valid = false;
		return;
	}

	compileShaderSource(InjectDefines(vSrc, defines), InjectDefines(fSrc, defines));
}



GLuint Shader::compileShader(GLenum shaderType, const char* shaderSource, const std::string& shaderName) {
	GLuint shader = glCreateShader(shaderType);
	glShaderSource(shader, 1, &shaderSource, nullptr);
	glCompileShader(shader);
	checkCompileErrors(shader, shaderName);
	return shader;
}



void Shader::compileShaderSource(const std::string& vertexShaderSrc, const std::string& fragmentShaderSrc) {
	GLuint vertex = compileShader(GL_VERTEX_SHADER, vertexShaderSrc.c_str(), "VERTEX");
	GLuint fragment = compileShader(GL_FRAGMENT_SHADER, fragmentShaderSrc.c_str(), "FRAGMENT");

	id = glCreateProgram();
	glAttachShader(id, vertex);
	glAttachShader(id, fragment);
	glLinkProgram(id);
	
	GLint success;
	glGetProgramiv(id, GL_LINK_STATUS, &success);
	if (success) {
		m_Valid = true;
	} else {
		m_Valid = false;
	}
	checkCompileErrors(id, "PROGRAM");

	glDeleteShader(vertex);
	glDeleteShader(fragment);
}



void Shader::checkCompileErrors(GLuint shader, const std::string& type) {
	GLint success;
	if (type != "PROGRAM") {
		glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
		if (!success) {
			char infoLog[1024];
			glGetShaderInfoLog(shader, 1024, nullptr, infoLog);
			std::cerr << "ERROR::SHADER_COMPILATION_ERROR of type: " << type << "\n"
					  << infoLog << "\n";
		}
	} else {
		glGetProgramiv(shader, GL_LINK_STATUS, &success);
		if (!success) {
			char infoLog[1024];
			glGetProgramInfoLog(shader, 1024, nullptr, infoLog);
			std::cerr << "ERROR::PROGRAM_LINKING_ERROR of type: " << type << "\n"
					  << infoLog << "\n";
		}
	}
}
} // namespace HuntEngine