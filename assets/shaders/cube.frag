#version 450
layout(location=0) in vec3 albedo;
layout(location=1) in vec3 worldPosition;
layout(location=2) in vec3 worldNormal;
layout(location=3) in vec3 material;
layout(location=0) out vec4 outColor;
const float PI=3.14159265359;
float hash31(vec3 p){p=fract(p*0.1031);p+=dot(p,p.yzx+33.33);return fract((p.x+p.y)*p.z);}
float noise3(vec3 p){
 vec3 i=floor(p),f=fract(p); f=f*f*(3.0-2.0*f);
 float a=hash31(i),b=hash31(i+vec3(1,0,0)),c=hash31(i+vec3(0,1,0)),d=hash31(i+vec3(1,1,0));
 float e=hash31(i+vec3(0,0,1)),f1=hash31(i+vec3(1,0,1)),g=hash31(i+vec3(0,1,1)),h=hash31(i+vec3(1,1,1));
 return mix(mix(mix(a,b,f.x),mix(c,d,f.x),f.y),mix(mix(e,f1,f.x),mix(g,h,f.x),f.y),f.z);
}
vec3 fresnelSchlick(float c,vec3 F0){return F0+(1.0-F0)*pow(clamp(1.0-c,0.0,1.0),5.0);}
float distributionGGX(vec3 N,vec3 H,float r){float a=r*r,a2=a*a,n=max(dot(N,H),0.0),n2=n*n,d=n2*(a2-1.0)+1.0;return a2/max(PI*d*d,0.0001);}
float geometrySchlickGGX(float n,float r){float k=(r+1.0);k=k*k/8.0;return n/max(n*(1.0-k)+k,0.0001);}
float geometrySmith(vec3 N,vec3 V,vec3 L,float r){return geometrySchlickGGX(max(dot(N,V),0.0),r)*geometrySchlickGGX(max(dot(N,L),0.0),r);}
vec3 aces(vec3 c){return clamp((c*(2.51*c+0.03))/(c*(2.43*c+0.59)+0.14),0.0,1.0);}
void main(){
 float rough=clamp(material.x,0.045,1.0),metal=clamp(material.y,0.0,1.0);
 if(material.z>0.5){outColor=vec4(aces(albedo*1.18),1.0);return;}
 vec3 N=normalize(worldNormal),V=normalize(vec3(0.0,1.72,10.0)-worldPosition);
 vec3 L=normalize(vec3(-0.40,0.52,-0.75)),H=normalize(V+L);
 float detail=noise3(worldPosition*2.4)*0.72+noise3(worldPosition*9.0)*0.28;
 vec3 base=max(albedo*(1.0+(detail-0.5)*(rough>0.5?0.075:0.018)),vec3(0.0));
 vec3 F0=mix(vec3(0.04),base,metal),F=fresnelSchlick(max(dot(H,V),0.0),F0);
 float D=distributionGGX(N,H,rough),G=geometrySmith(N,V,L,rough);
 vec3 spec=(D*G*F)/max(4.0*max(dot(N,V),0.0)*max(dot(N,L),0.0),0.0001);
 vec3 kd=(vec3(1.0)-F)*(1.0-metal);
 vec3 direct=(kd*base/PI+spec)*vec3(3.2,2.95,2.55)*max(dot(N,L),0.0);
 float skyFill=mix(0.22,0.42,clamp(N.y*0.5+0.5,0.0,1.0));
 vec3 ambient=base*vec3(0.22,0.34,0.48)*skyFill;
 float distanceToCamera=length(worldPosition-vec3(0.0,1.72,10.0));
 float haze=smoothstep(48.0,145.0,distanceToCamera)*0.34;
 vec3 color=mix(direct+ambient,vec3(0.40,0.62,0.82),haze);
 outColor=vec4(aces(color),1.0);
}
