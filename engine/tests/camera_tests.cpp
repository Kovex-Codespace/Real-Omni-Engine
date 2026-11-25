#include "roe_camera.h"
#include <cmath>
#include <cstdlib>
#include <iostream>
void require(bool v,const char* m){if(!v){std::cerr<<"FAILED: "<<m<<'\n';std::abort();}}
int main(){roe::Camera c;roe::Mat4 v{},p{};require(c.IsValid(),"default camera valid");require(c.ViewMatrix(v),"view matrix");require(c.ProjectionMatrix(16.0f/9.0f,p),"perspective matrix");require(std::abs(p.values[11]+1)<1e-6f,"perspective homogeneous term");require(p.values[0]>0&&p.values[5]<0,"Vulkan projection axes");require(!c.ProjectionMatrix(0,p),"zero aspect rejected");c.position=c.target;require(!c.ViewMatrix(v),"coincident target rejected");c.position={0,0,5};c.projection=roe::CameraProjection::Orthographic;require(c.ProjectionMatrix(1,p),"orthographic matrix");c.near_plane=100;c.far_plane=10;require(!c.IsValid(),"invalid clip range rejected");std::cout<<"Camera tests passed.\n";}
