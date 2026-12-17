(function dartProgram(){function copyProperties(a,b){var t=Object.keys(a)
for(var s=0;s<t.length;s++){var r=t[s]
b[r]=a[r]}}function mixinPropertiesHard(a,b){var t=Object.keys(a)
for(var s=0;s<t.length;s++){var r=t[s]
if(!b.hasOwnProperty(r)){b[r]=a[r]}}}function mixinPropertiesEasy(a,b){Object.assign(b,a)}var z=function(){var t=function(){}
t.prototype={p:{}}
var s=new t()
if(!(Object.getPrototypeOf(s)&&Object.getPrototypeOf(s).p===t.prototype.p))return false
try{if(typeof navigator!="undefined"&&typeof navigator.userAgent=="string"&&navigator.userAgent.indexOf("Chrome/")>=0)return true
if(typeof version=="function"&&version.length==0){var r=version()
if(/^\d+\.\d+\.\d+\.\d+$/.test(r))return true}}catch(q){}return false}()
function inherit(a,b){a.prototype.constructor=a
a.prototype["$i"+a.name]=a
if(b!=null){if(z){Object.setPrototypeOf(a.prototype,b.prototype)
return}var t=Object.create(b.prototype)
copyProperties(a.prototype,t)
a.prototype=t}}function inheritMany(a,b){for(var t=0;t<b.length;t++){inherit(b[t],a)}}function mixinEasy(a,b){mixinPropertiesEasy(b.prototype,a.prototype)
a.prototype.constructor=a}function mixinHard(a,b){mixinPropertiesHard(b.prototype,a.prototype)
a.prototype.constructor=a}function lazy(a,b,c,d){var t=a
a[b]=t
a[c]=function(){if(a[b]===t){a[b]=d()}a[c]=function(){return this[b]}
return a[b]}}function lazyFinal(a,b,c,d){var t=a
a[b]=t
a[c]=function(){if(a[b]===t){var s=d()
if(a[b]!==t){A.dr(b)}a[b]=s}var r=a[b]
a[c]=function(){return r}
return r}}function makeConstList(a,b){if(b!=null)A.aS(a,b)
a.$flags=7
return a}function convertToFastObject(a){function t(){}t.prototype=a
new t()
return a}function convertAllToFastObject(a){for(var t=0;t<a.length;++t){convertToFastObject(a[t])}}var y=0
function instanceTearOffGetter(a,b){var t=null
return a?function(c){if(t===null)t=A.ba(b)
return new t(c,this)}:function(){if(t===null)t=A.ba(b)
return new t(this,null)}}function staticTearOffGetter(a){var t=null
return function(){if(t===null)t=A.ba(a).prototype
return t}}var x=0
function tearOffParameters(a,b,c,d,e,f,g,h,i,j){if(typeof h=="number"){h+=x}return{co:a,iS:b,iI:c,rC:d,dV:e,cs:f,fs:g,fT:h,aI:i||0,nDA:j}}function installStaticTearOff(a,b,c,d,e,f,g,h){var t=tearOffParameters(a,true,false,c,d,e,f,g,h,false)
var s=staticTearOffGetter(t)
a[b]=s}function installInstanceTearOff(a,b,c,d,e,f,g,h,i,j){c=!!c
var t=tearOffParameters(a,false,c,d,e,f,g,h,i,!!j)
var s=instanceTearOffGetter(c,t)
a[b]=s}function setOrUpdateInterceptorsByTag(a){var t=v.interceptorsByTag
if(!t){v.interceptorsByTag=a
return}copyProperties(a,t)}function setOrUpdateLeafTags(a){var t=v.leafTags
if(!t){v.leafTags=a
return}copyProperties(a,t)}function updateTypes(a){var t=v.types
var s=t.length
t.push.apply(t,a)
return s}function updateHolder(a,b){copyProperties(b,a)
return a}var hunkHelpers=function(){var t=function(a,b,c,d,e){return function(f,g,h,i){return installInstanceTearOff(f,g,a,b,c,d,[h],i,e,false)}},s=function(a,b,c,d){return function(e,f,g,h){return installStaticTearOff(e,f,a,b,c,[g],h,d)}}
return{inherit:inherit,inheritMany:inheritMany,mixin:mixinEasy,mixinHard:mixinHard,installStaticTearOff:installStaticTearOff,installInstanceTearOff:installInstanceTearOff,_instance_0u:t(0,0,null,["$0"],0),_instance_1u:t(0,1,null,["$1"],0),_instance_2u:t(0,2,null,["$2"],0),_instance_0i:t(1,0,null,["$0"],0),_instance_1i:t(1,1,null,["$1"],0),_instance_2i:t(1,2,null,["$2"],0),_static_0:s(0,null,["$0"],0),_static_1:s(1,null,["$1"],0),_static_2:s(2,null,["$2"],0),makeConstList:makeConstList,lazy:lazy,lazyFinal:lazyFinal,updateHolder:updateHolder,convertToFastObject:convertToFastObject,updateTypes:updateTypes,setOrUpdateInterceptorsByTag:setOrUpdateInterceptorsByTag,setOrUpdateLeafTags:setOrUpdateLeafTags}}()
function initializeDeferredHunk(a){x=v.types.length
a(hunkHelpers,v,w,$)}var J={
bf(a,b,c,d){return{i:a,p:b,e:c,x:d}},
bc(a){var t,s,r,q,p,o="_$dart_js",n=a[v.dispatchPropertyName]
if(n==null)if($.bd==null){A.dg()
n=a[v.dispatchPropertyName]}if(n!=null){t=n.p
if(!1===t)return n.i
if(!0===t)return a
s=Object.getPrototypeOf(a)
if(t===s)return n.i
if(n.e===s)throw A.m(A.bs("Return interceptor for "+A.X(t(a,n))))}r=a.constructor
if(r==null)q=null
else{p=$.aM
if(p==null)p=$.aM=A.aV(o)
q=r[p]}if(q!=null)return q
q=A.dl(a)
if(q!=null)return q
if(typeof a=="function")return B.q
t=Object.getPrototypeOf(a)
if(t==null)return B.h
if(t===Object.prototype)return B.h
if(typeof r=="function"){p=$.aM
if(p==null)p=$.aM=A.aV(o)
Object.defineProperty(r,p,{value:B.c,enumerable:false,writable:true,configurable:true})
return B.c}return B.c},
a7(a){if(typeof a=="number"){if(Math.floor(a)==a)return J.L.prototype
return J.af.prototype}if(typeof a=="string")return J.O.prototype
if(a==null)return J.M.prototype
if(typeof a=="boolean")return J.K.prototype
if(Array.isArray(a))return J.n.prototype
if(typeof a!="object"){if(typeof a=="function")return J.v.prototype
if(typeof a=="symbol")return J.R.prototype
if(typeof a=="bigint")return J.P.prototype
return a}if(a instanceof A.j)return a
return J.bc(a)},
db(a){if(typeof a=="string")return J.O.prototype
if(a==null)return a
if(Array.isArray(a))return J.n.prototype
if(typeof a!="object"){if(typeof a=="function")return J.v.prototype
if(typeof a=="symbol")return J.R.prototype
if(typeof a=="bigint")return J.P.prototype
return a}if(a instanceof A.j)return a
return J.bc(a)},
dc(a){if(a==null)return a
if(Array.isArray(a))return J.n.prototype
if(typeof a!="object"){if(typeof a=="function")return J.v.prototype
if(typeof a=="symbol")return J.R.prototype
if(typeof a=="bigint")return J.P.prototype
return a}if(a instanceof A.j)return a
return J.bc(a)},
c0(a){return J.dc(a).gv(a)},
bg(a){return J.db(a).gj(a)},
c1(a){return J.a7(a).gi(a)},
a9(a){return J.a7(a).h(a)},
ad:function ad(){},
K:function K(){},
M:function M(){},
Q:function Q(){},
w:function w(){},
aq:function aq(){},
Z:function Z(){},
v:function v(){},
P:function P(){},
R:function R(){},
n:function n(a){this.$ti=a},
ae:function ae(){},
aC:function aC(a){this.$ti=a},
aa:function aa(a,b,c){var _=this
_.a=a
_.b=b
_.c=0
_.d=null
_.$ti=c},
N:function N(){},
L:function L(){},
af:function af(){},
O:function O(){}},A={b0:function b0(){},
dk(a){var t,s
for(t=$.a6.length,s=0;s<t;++s)if(a===$.a6[s])return!0
return!1},
aD:function aD(a){this.a=a},
ag:function ag(a,b,c){var _=this
_.a=a
_.b=b
_.c=0
_.d=null
_.$ti=c},
l:function l(){},
bX(a){var t=A.bW(a)
if(t!=null)return t
return"minified:"+a},
dD(a,b){var t
if(b!=null){t=b.x
if(t!=null)return t}return u.p.b(a)},
X(a){var t
if(typeof a=="string")return a
if(typeof a=="number"){if(a!==0)return""+a}else if(!0===a)return"true"
else if(!1===a)return"false"
else if(a==null)return"null"
t=J.a9(a)
return t},
ar(a){var t,s,r,q
if(a instanceof A.j)return A.p(A.a8(a),null)
t=J.a7(a)
if(t===B.o||t===B.r||u.o.b(a)){s=B.d(a)
if(s!=="Object"&&s!=="")return s
r=a.constructor
if(typeof r=="function"){q=r.name
if(typeof q=="string"&&q!=="Object"&&q!=="")return q}}return A.p(A.a8(a),null)},
ce(a){var t,s,r
if(typeof a=="number"||A.b8(a))return J.a9(a)
if(typeof a=="string")return JSON.stringify(a)
if(a instanceof A.z)return a.h(0)
t=$.c_()
for(s=0;s<1;++s){r=t[s].B(a)
if(r!=null)return r}return"Instance of '"+A.ar(a)+"'"},
be(a,b){if(a==null)J.bg(a)
throw A.m(A.da(a,b))},
da(a,b){var t,s="index"
if(!A.bL(b))return new A.J(!0,b,s,null)
t=J.bg(a)
if(b<0||b>=t)return new A.aB(t,!0,b,s,"Index out of range")
return new A.aE(!0,b,s,"Value not in range")},
m(a){return A.k(a,new Error())},
k(a,b){var t
if(a==null)a=new A.aJ()
b.dartException=a
t=A.dt
if("defineProperty" in Object){Object.defineProperty(b,"message",{get:t})
b.name=""}else b.toString=t
return b},
dt(){return J.a9(this.dartException)},
bV(a,b){throw A.k(a,b==null?new Error():b)},
ds(a,b,c){var t
if(b==null)b=0
if(c==null)c=0
t=Error()
A.bV(A.cL(a,b,c),t)},
cL(a,b,c){var t,s,r,q,p,o,n,m,l
if(typeof b=="string")t=b
else{s="[]=;add;removeWhere;retainWhere;removeRange;setRange;setInt8;setInt16;setInt32;setUint8;setUint16;setUint32;setFloat32;setFloat64".split(";")
r=s.length
q=b
if(q>r){c=q/r|0
q%=r}t=s[q]}p=typeof c=="string"?c:"modify;remove from;add to".split(";")[c]
o=u.j.b(a)?"list":"ByteData"
n=a.$flags|0
m="a "
if((n&4)!==0)l="constant "
else if((n&2)!==0){l="unmodifiable "
m="an "}else l=(n&1)!==0?"fixed-length ":""
return new A.as("'"+t+"': Cannot "+p+" "+m+l+o)},
dq(a){throw A.m(A.bm(a))},
c8(a1){var t,s,r,q,p,o,n,m,l,k,j=a1.co,i=a1.iS,h=a1.iI,g=a1.nDA,f=a1.aI,e=a1.fs,d=a1.cs,c=e[0],b=d[0],a=j[c],a0=a1.fT
a0.toString
t=i?Object.create(new A.aG().constructor.prototype):Object.create(new A.ac(null,null).constructor.prototype)
t.$initialize=t.constructor
s=i?function static_tear_off(){this.$initialize()}:function tear_off(a2,a3){this.$initialize(a2,a3)}
t.constructor=s
s.prototype=t
t.$_name=c
t.$_target=a
r=!i
if(r)q=A.bl(c,a,h,g)
else{t.$static_name=c
q=a}t.$S=A.c4(a0,i,h)
t[b]=q
for(p=q,o=1;o<e.length;++o){n=e[o]
if(typeof n=="string"){m=j[n]
l=n
n=m}else l=""
k=d[o]
if(k!=null){if(r)n=A.bl(l,n,h,g)
t[k]=n}if(o===f)p=n}t.$C=p
t.$R=a1.rC
t.$D=a1.dV
return s},
c4(a,b,c){if(typeof a=="number")return a
if(typeof a=="string"){if(b)throw A.m("Cannot compute signature for static tearoff.")
return function(d,e){return function(){return e(this,d)}}(a,A.c2)}throw A.m("Error in functionType of tearoff")},
c5(a,b,c,d){var t=A.bk
switch(b?-1:a){case 0:return function(e,f){return function(){return f(this)[e]()}}(c,t)
case 1:return function(e,f){return function(g){return f(this)[e](g)}}(c,t)
case 2:return function(e,f){return function(g,h){return f(this)[e](g,h)}}(c,t)
case 3:return function(e,f){return function(g,h,i){return f(this)[e](g,h,i)}}(c,t)
case 4:return function(e,f){return function(g,h,i,j){return f(this)[e](g,h,i,j)}}(c,t)
case 5:return function(e,f){return function(g,h,i,j,k){return f(this)[e](g,h,i,j,k)}}(c,t)
default:return function(e,f){return function(){return e.apply(f(this),arguments)}}(d,t)}},
bl(a,b,c,d){if(c)return A.c7(a,b,d)
return A.c5(b.length,d,a,b)},
c6(a,b,c,d){var t=A.bk,s=A.c3
switch(b?-1:a){case 0:throw A.m(new A.aF("Intercepted function with no arguments."))
case 1:return function(e,f,g){return function(){return f(this)[e](g(this))}}(c,s,t)
case 2:return function(e,f,g){return function(h){return f(this)[e](g(this),h)}}(c,s,t)
case 3:return function(e,f,g){return function(h,i){return f(this)[e](g(this),h,i)}}(c,s,t)
case 4:return function(e,f,g){return function(h,i,j){return f(this)[e](g(this),h,i,j)}}(c,s,t)
case 5:return function(e,f,g){return function(h,i,j,k){return f(this)[e](g(this),h,i,j,k)}}(c,s,t)
case 6:return function(e,f,g){return function(h,i,j,k,l){return f(this)[e](g(this),h,i,j,k,l)}}(c,s,t)
default:return function(e,f,g){return function(){var r=[g(this)]
Array.prototype.push.apply(r,arguments)
return e.apply(f(this),r)}}(d,s,t)}},
c7(a,b,c){var t,s
if($.bi==null)$.bi=A.bh("interceptor")
if($.bj==null)$.bj=A.bh("receiver")
t=b.length
s=A.c6(t,c,a,b)
return s},
ba(a){return A.c8(a)},
c2(a,b){return A.aP(v.typeUniverse,A.a8(a.a),b)},
bk(a){return a.a},
c3(a){return a.b},
bh(a){var t,s,r,q=new A.ac("receiver","interceptor"),p=Object.getOwnPropertyNames(q)
p.$flags=1
t=p
for(p=t.length,s=0;s<p;++s){r=t[s]
if(q[r]===a)return r}throw A.m(new A.J(!1,null,null,"Field name "+a+" not found."))},
aV(a){return v.getIsolateTag(a)},
dl(a){var t,s,r,q,p,o=A.b5($.bR.$1(a)),n=$.aU[o]
if(n!=null){Object.defineProperty(a,v.dispatchPropertyName,{value:n,enumerable:false,writable:true,configurable:true})
return n.i}t=$.aZ[o]
if(t!=null)return t
s=v.interceptorsByTag[o]
if(s==null){r=A.b6($.bP.$2(a,o))
if(r!=null){n=$.aU[r]
if(n!=null){Object.defineProperty(a,v.dispatchPropertyName,{value:n,enumerable:false,writable:true,configurable:true})
return n.i}t=$.aZ[r]
if(t!=null)return t
s=v.interceptorsByTag[r]
o=r}}if(s==null)return null
t=s.prototype
q=o[0]
if(q==="!"){n=A.b_(t)
$.aU[o]=n
Object.defineProperty(a,v.dispatchPropertyName,{value:n,enumerable:false,writable:true,configurable:true})
return n.i}if(q==="~"){$.aZ[o]=t
return t}if(q==="-"){p=A.b_(t)
Object.defineProperty(Object.getPrototypeOf(a),v.dispatchPropertyName,{value:p,enumerable:false,writable:true,configurable:true})
return p.i}if(q==="+")return A.bT(a,t)
if(q==="*")throw A.m(A.bs(o))
if(v.leafTags[o]===true){p=A.b_(t)
Object.defineProperty(Object.getPrototypeOf(a),v.dispatchPropertyName,{value:p,enumerable:false,writable:true,configurable:true})
return p.i}else return A.bT(a,t)},
bT(a,b){var t=Object.getPrototypeOf(a)
Object.defineProperty(t,v.dispatchPropertyName,{value:J.bf(b,t,null,null),enumerable:false,writable:true,configurable:true})
return b},
b_(a){return J.bf(a,!1,null,!!a.$io)},
dn(a,b,c){var t=b.prototype
if(v.leafTags[a]===true)return A.b_(t)
else return J.bf(t,c,null,null)},
dg(){if(!0===$.bd)return
$.bd=!0
A.dh()},
dh(){var t,s,r,q,p,o,n,m
$.aU=Object.create(null)
$.aZ=Object.create(null)
A.df()
t=v.interceptorsByTag
s=Object.getOwnPropertyNames(t)
if(typeof window!="undefined"){window
r=function(){}
for(q=0;q<s.length;++q){p=s[q]
o=$.bU.$1(p)
if(o!=null){n=A.dn(p,t[p],o)
if(n!=null){Object.defineProperty(o,v.dispatchPropertyName,{value:n,enumerable:false,writable:true,configurable:true})
r.prototype=o}}}}for(q=0;q<s.length;++q){p=s[q]
if(/^[A-Za-z_]/.test(p)){m=t[p]
t["!"+p]=m
t["~"+p]=m
t["-"+p]=m
t["+"+p]=m
t["*"+p]=m}}},
df(){var t,s,r,q,p,o,n=B.i()
n=A.H(B.j,A.H(B.k,A.H(B.e,A.H(B.e,A.H(B.l,A.H(B.m,A.H(B.n(B.d),n)))))))
if(typeof dartNativeDispatchHooksTransformer!="undefined"){t=dartNativeDispatchHooksTransformer
if(typeof t=="function")t=[t]
if(Array.isArray(t))for(s=0;s<t.length;++s){r=t[s]
if(typeof r=="function")n=r(n)||n}}q=n.getTag
p=n.getUnknownTag
o=n.prototypeForTag
$.bR=new A.aW(q)
$.bP=new A.aX(p)
$.bU=new A.aY(o)},
H(a,b){return a(b)||b},
d9(a,b){var t=b.length,s=v.rttc[""+t+";"+a]
if(s==null)return null
if(t===0)return s
if(t===s.length)return s.apply(null,b)
return s(b)},
Y:function Y(){},
z:function z(){},
ax:function ax(){},
aI:function aI(){},
aG:function aG(){},
ac:function ac(a,b){this.a=a
this.b=b},
aF:function aF(a){this.a=a},
aW:function aW(a){this.a=a},
aX:function aX(a){this.a=a},
aY:function aY(a){this.a=a},
E:function E(){},
U:function U(){},
ah:function ah(){},
F:function F(){},
S:function S(){},
T:function T(){},
ai:function ai(){},
aj:function aj(){},
ak:function ak(){},
al:function al(){},
am:function am(){},
an:function an(){},
ao:function ao(){},
V:function V(){},
ap:function ap(){},
a_:function a_(){},
a0:function a0(){},
a1:function a1(){},
a2:function a2(){},
b1(a,b){var t=b.c
return t==null?b.c=A.a4(a,"bn",[b.x]):t},
br(a){var t=a.w
if(t===6||t===7)return A.br(a.x)
return t===11||t===12},
cf(a){return a.as},
bb(a){return A.aO(v.typeUniverse,a,!1)},
B(a0,a1,a2,a3){var t,s,r,q,p,o,n,m,l,k,j,i,h,g,f,e,d,c,b,a=a1.w
switch(a){case 5:case 1:case 2:case 3:case 4:return a1
case 6:t=a1.x
s=A.B(a0,t,a2,a3)
if(s===t)return a1
return A.bz(a0,s,!0)
case 7:t=a1.x
s=A.B(a0,t,a2,a3)
if(s===t)return a1
return A.by(a0,s,!0)
case 8:r=a1.y
q=A.G(a0,r,a2,a3)
if(q===r)return a1
return A.a4(a0,a1.x,q)
case 9:p=a1.x
o=A.B(a0,p,a2,a3)
n=a1.y
m=A.G(a0,n,a2,a3)
if(o===p&&m===n)return a1
return A.b2(a0,o,m)
case 10:l=a1.x
k=a1.y
j=A.G(a0,k,a2,a3)
if(j===k)return a1
return A.bA(a0,l,j)
case 11:i=a1.x
h=A.B(a0,i,a2,a3)
g=a1.y
f=A.d6(a0,g,a2,a3)
if(h===i&&f===g)return a1
return A.bx(a0,h,f)
case 12:e=a1.y
a3+=e.length
d=A.G(a0,e,a2,a3)
p=a1.x
o=A.B(a0,p,a2,a3)
if(d===e&&o===p)return a1
return A.b3(a0,o,d,!0)
case 13:c=a1.x
if(c<a3)return a1
b=a2[c-a3]
if(b==null)return a1
return b
default:throw A.m(A.ab("Attempted to substitute unexpected RTI kind "+a))}},
G(a,b,c,d){var t,s,r,q,p=b.length,o=A.aQ(p)
for(t=!1,s=0;s<p;++s){r=b[s]
q=A.B(a,r,c,d)
if(q!==r)t=!0
o[s]=q}return t?o:b},
d7(a,b,c,d){var t,s,r,q,p,o,n=b.length,m=A.aQ(n)
for(t=!1,s=0;s<n;s+=3){r=b[s]
q=b[s+1]
p=b[s+2]
o=A.B(a,p,c,d)
if(o!==p)t=!0
m.splice(s,3,r,q,o)}return t?m:b},
d6(a,b,c,d){var t,s=b.a,r=A.G(a,s,c,d),q=b.b,p=A.G(a,q,c,d),o=b.c,n=A.d7(a,o,c,d)
if(r===s&&p===q&&n===o)return b
t=new A.at()
t.a=r
t.b=p
t.c=n
return t},
aS(a,b){a[v.arrayRti]=b
return a},
bQ(a){var t=a.$S
if(t!=null){if(typeof t=="number")return A.de(t)
return a.$S()}return null},
di(a,b){var t
if(A.br(b))if(a instanceof A.z){t=A.bQ(a)
if(t!=null)return t}return A.a8(a)},
a8(a){if(a instanceof A.j)return A.bJ(a)
if(Array.isArray(a))return A.aR(a)
return A.b7(J.a7(a))},
aR(a){var t=a[v.arrayRti],s=u.b
if(t==null)return s
if(t.constructor!==s.constructor)return s
return t},
bJ(a){var t=a.$ti
return t!=null?t:A.b7(a)},
b7(a){var t=a.constructor,s=t.$ccache
if(s!=null)return s
return A.cS(a,t)},
cS(a,b){var t=a instanceof A.z?Object.getPrototypeOf(Object.getPrototypeOf(a)).constructor:b,s=A.cC(v.typeUniverse,t.name)
b.$ccache=s
return s},
de(a){var t,s=v.types,r=s[a]
if(typeof r=="string"){t=A.aO(v.typeUniverse,r,!1)
s[a]=t
return t}return r},
dd(a){return A.C(A.bJ(a))},
d5(a){var t=a instanceof A.z?A.bQ(a):null
if(t!=null)return t
if(u.R.b(a))return J.c1(a).a
if(Array.isArray(a))return A.aR(a)
return A.a8(a)},
C(a){var t=a.r
return t==null?a.r=new A.aN(a):t},
t(a){return A.C(A.aO(v.typeUniverse,a,!1))},
cR(a){var t=this
t.b=A.d4(t)
return t.b(a)},
d4(a){var t,s,r,q,p
if(a===u.K)return A.cY
if(A.D(a))return A.d1
t=a.w
if(t===6)return A.cP
if(t===1)return A.bN
if(t===7)return A.cT
s=A.d3(a)
if(s!=null)return s
if(t===8){r=a.x
if(a.y.every(A.D)){a.f="$i"+r
if(r==="c")return A.cW
if(a===u.m)return A.cV
return A.d0}}else if(t===10){q=A.d9(a.x,a.y)
p=q==null?A.bN:q
return p==null?A.bG(p):p}return A.cN},
d3(a){if(a.w===8){if(a===u.S)return A.bL
if(a===u.i||a===u.H)return A.cX
if(a===u.N)return A.d_
if(a===u.y)return A.b8}return null},
cQ(a){var t=this,s=A.cM
if(A.D(t))s=A.cK
else if(t===u.K)s=A.bG
else if(A.I(t)){s=A.cO
if(t===u.t)s=A.cG
else if(t===u.v)s=A.b6
else if(t===u.u)s=A.cE
else if(t===u.n)s=A.bF
else if(t===u.I)s=A.cF
else if(t===u.z)s=A.cI}else if(t===u.S)s=A.b4
else if(t===u.N)s=A.b5
else if(t===u.y)s=A.bE
else if(t===u.H)s=A.cJ
else if(t===u.i)s=A.av
else if(t===u.m)s=A.cH
t.a=s
return t.a(a)},
cN(a){var t=this
if(a==null)return A.I(t)
return A.dj(v.typeUniverse,A.di(a,t),t)},
cP(a){if(a==null)return!0
return this.x.b(a)},
d0(a){var t,s=this
if(a==null)return A.I(s)
t=s.f
if(a instanceof A.j)return!!a[t]
return!!J.a7(a)[t]},
cW(a){var t,s=this
if(a==null)return A.I(s)
if(typeof a!="object")return!1
if(Array.isArray(a))return!0
t=s.f
if(a instanceof A.j)return!!a[t]
return!!J.a7(a)[t]},
cV(a){var t=this
if(a==null)return!1
if(typeof a=="object"){if(a instanceof A.j)return!!a[t.f]
return!0}if(typeof a=="function")return!0
return!1},
bM(a){if(typeof a=="object"){if(a instanceof A.j)return u.m.b(a)
return!0}if(typeof a=="function")return!0
return!1},
cM(a){var t=this
if(a==null){if(A.I(t))return a}else if(t.b(a))return a
throw A.k(A.bH(a,t),new Error())},
cO(a){var t=this
if(a==null||t.b(a))return a
throw A.k(A.bH(a,t),new Error())},
bH(a,b){return new A.au("TypeError: "+A.bt(a,A.p(b,null)))},
bt(a,b){return A.aA(a)+": type '"+A.p(A.d5(a),null)+"' is not a subtype of type '"+b+"'"},
q(a,b){return new A.au("TypeError: "+A.bt(a,b))},
cT(a){var t=this
return t.x.b(a)||A.b1(v.typeUniverse,t).b(a)},
cY(a){return a!=null},
bG(a){if(a!=null)return a
throw A.k(A.q(a,"Object"),new Error())},
d1(a){return!0},
cK(a){return a},
bN(a){return!1},
b8(a){return!0===a||!1===a},
bE(a){if(!0===a)return!0
if(!1===a)return!1
throw A.k(A.q(a,"bool"),new Error())},
cE(a){if(!0===a)return!0
if(!1===a)return!1
if(a==null)return a
throw A.k(A.q(a,"bool?"),new Error())},
av(a){if(typeof a=="number")return a
throw A.k(A.q(a,"double"),new Error())},
cF(a){if(typeof a=="number")return a
if(a==null)return a
throw A.k(A.q(a,"double?"),new Error())},
bL(a){return typeof a=="number"&&Math.floor(a)===a},
b4(a){if(typeof a=="number"&&Math.floor(a)===a)return a
throw A.k(A.q(a,"int"),new Error())},
cG(a){if(typeof a=="number"&&Math.floor(a)===a)return a
if(a==null)return a
throw A.k(A.q(a,"int?"),new Error())},
cX(a){return typeof a=="number"},
cJ(a){if(typeof a=="number")return a
throw A.k(A.q(a,"num"),new Error())},
bF(a){if(typeof a=="number")return a
if(a==null)return a
throw A.k(A.q(a,"num?"),new Error())},
d_(a){return typeof a=="string"},
b5(a){if(typeof a=="string")return a
throw A.k(A.q(a,"String"),new Error())},
b6(a){if(typeof a=="string")return a
if(a==null)return a
throw A.k(A.q(a,"String?"),new Error())},
cH(a){if(A.bM(a))return a
throw A.k(A.q(a,"JSObject"),new Error())},
cI(a){if(a==null)return a
if(A.bM(a))return a
throw A.k(A.q(a,"JSObject?"),new Error())},
bO(a,b){var t,s,r
for(t="",s="",r=0;r<a.length;++r,s=", ")t+=s+A.p(a[r],b)
return t},
d2(a,b){var t,s,r,q,p,o,n=a.x,m=a.y
if(""===n)return"("+A.bO(m,b)+")"
t=m.length
s=n.split(",")
r=s.length-t
for(q="(",p="",o=0;o<t;++o,p=", "){q+=p
if(r===0)q+="{"
q+=A.p(m[o],b)
if(r>=0)q+=" "+s[r];++r}return q+"})"},
bI(a2,a3,a4){var t,s,r,q,p,o,n,m,l,k,j,i,h,g,f,e,d,c,b,a,a0=", ",a1=null
if(a4!=null){t=a4.length
if(a3==null)a3=A.aS([],u.s)
else a1=a3.length
s=a3.length
for(r=t;r>0;--r)B.f.u(a3,"T"+(s+r))
for(q=u.X,p="<",o="",r=0;r<t;++r,o=a0){n=a3.length
m=n-1-r
if(!(m>=0))return A.be(a3,m)
p=p+o+a3[m]
l=a4[r]
k=l.w
if(!(k===2||k===3||k===4||k===5||l===q))p+=" extends "+A.p(l,a3)}p+=">"}else p=""
q=a2.x
j=a2.y
i=j.a
h=i.length
g=j.b
f=g.length
e=j.c
d=e.length
c=A.p(q,a3)
for(b="",a="",r=0;r<h;++r,a=a0)b+=a+A.p(i[r],a3)
if(f>0){b+=a+"["
for(a="",r=0;r<f;++r,a=a0)b+=a+A.p(g[r],a3)
b+="]"}if(d>0){b+=a+"{"
for(a="",r=0;r<d;r+=3,a=a0){b+=a
if(e[r+1])b+="required "
b+=A.p(e[r+2],a3)+" "+e[r]}b+="}"}if(a1!=null){a3.toString
a3.length=a1}return p+"("+b+") => "+c},
p(a,b){var t,s,r,q,p,o,n,m=a.w
if(m===5)return"erased"
if(m===2)return"dynamic"
if(m===3)return"void"
if(m===1)return"Never"
if(m===4)return"any"
if(m===6){t=a.x
s=A.p(t,b)
r=t.w
return(r===11||r===12?"("+s+")":s)+"?"}if(m===7)return"FutureOr<"+A.p(a.x,b)+">"
if(m===8){q=A.d8(a.x)
p=a.y
return p.length>0?q+("<"+A.bO(p,b)+">"):q}if(m===10)return A.d2(a,b)
if(m===11)return A.bI(a,b,null)
if(m===12)return A.bI(a.x,b,a.y)
if(m===13){o=a.x
n=b.length
o=n-1-o
if(!(o>=0&&o<n))return A.be(b,o)
return b[o]}return"?"},
d8(a){var t=A.bW(a)
if(t!=null)return t
return"minified:"+a},
cD(a,b){var t=a.tR[b]
while(typeof t=="string")t=a.tR[t]
return t},
cC(a,b){var t,s,r,q,p,o=a.eT,n=o[b]
if(n==null)return A.aO(a,b,!1)
else if(typeof n=="number"){t=n
s=A.a5(a,5,"#")
r=A.aQ(t)
for(q=0;q<t;++q)r[q]=s
p=A.a4(a,b,r)
o[b]=p
return p}else return n},
cA(a,b){return A.bC(a.tR,b)},
cz(a,b){return A.bC(a.eT,b)},
aO(a,b,c){var t,s=a.eC,r=s.get(b)
if(r!=null)return r
t=A.bB(a,null,b,!1)
s.set(b,t)
return t},
aP(a,b,c){var t,s,r=b.z
if(r==null)r=b.z=new Map()
t=r.get(c)
if(t!=null)return t
s=A.bB(a,b,c,!0)
r.set(c,s)
return s},
cB(a,b,c){var t,s,r,q=b.Q
if(q==null)q=b.Q=new Map()
t=c.as
s=q.get(t)
if(s!=null)return s
r=A.b2(a,b,c.w===9?c.y:[c])
q.set(t,r)
return r},
bB(a,b,c,d){return A.cs(A.cm(a,b,c,d))},
y(a,b){b.a=A.cQ
b.b=A.cR
return b},
a5(a,b,c){var t,s,r=a.eC.get(c)
if(r!=null)return r
t=new A.r(null,null)
t.w=b
t.as=c
s=A.y(a,t)
a.eC.set(c,s)
return s},
bz(a,b,c){var t,s=b.as+"?",r=a.eC.get(s)
if(r!=null)return r
t=A.cx(a,b,s,c)
a.eC.set(s,t)
return t},
cx(a,b,c,d){var t,s,r
if(d){t=b.w
s=!0
if(!A.D(b))if(!(b===u.P||b===u.T))if(t!==6)s=t===7&&A.I(b.x)
if(s)return b
else if(t===1)return u.P}r=new A.r(null,null)
r.w=6
r.x=b
r.as=c
return A.y(a,r)},
by(a,b,c){var t,s=b.as+"/",r=a.eC.get(s)
if(r!=null)return r
t=A.cv(a,b,s,c)
a.eC.set(s,t)
return t},
cv(a,b,c,d){var t,s
if(d){t=b.w
if(A.D(b)||b===u.K)return b
else if(t===1)return A.a4(a,"bn",[b])
else if(b===u.P||b===u.T)return u.O}s=new A.r(null,null)
s.w=7
s.x=b
s.as=c
return A.y(a,s)},
cy(a,b){var t,s,r=""+b+"^",q=a.eC.get(r)
if(q!=null)return q
t=new A.r(null,null)
t.w=13
t.x=b
t.as=r
s=A.y(a,t)
a.eC.set(r,s)
return s},
a3(a){var t,s,r,q=a.length
for(t="",s="",r=0;r<q;++r,s=",")t+=s+a[r].as
return t},
cu(a){var t,s,r,q,p,o=a.length
for(t="",s="",r=0;r<o;r+=3,s=","){q=a[r]
p=a[r+1]?"!":":"
t+=s+q+p+a[r+2].as}return t},
a4(a,b,c){var t,s,r,q=b
if(c.length>0)q+="<"+A.a3(c)+">"
t=a.eC.get(q)
if(t!=null)return t
s=new A.r(null,null)
s.w=8
s.x=b
s.y=c
if(c.length>0)s.c=c[0]
s.as=q
r=A.y(a,s)
a.eC.set(q,r)
return r},
b2(a,b,c){var t,s,r,q,p,o
if(b.w===9){t=b.x
s=b.y.concat(c)}else{s=c
t=b}r=t.as+(";<"+A.a3(s)+">")
q=a.eC.get(r)
if(q!=null)return q
p=new A.r(null,null)
p.w=9
p.x=t
p.y=s
p.as=r
o=A.y(a,p)
a.eC.set(r,o)
return o},
bA(a,b,c){var t,s,r="+"+(b+"("+A.a3(c)+")"),q=a.eC.get(r)
if(q!=null)return q
t=new A.r(null,null)
t.w=10
t.x=b
t.y=c
t.as=r
s=A.y(a,t)
a.eC.set(r,s)
return s},
bx(a,b,c){var t,s,r,q,p,o=b.as,n=c.a,m=n.length,l=c.b,k=l.length,j=c.c,i=j.length,h="("+A.a3(n)
if(k>0){t=m>0?",":""
h+=t+"["+A.a3(l)+"]"}if(i>0){t=m>0?",":""
h+=t+"{"+A.cu(j)+"}"}s=o+(h+")")
r=a.eC.get(s)
if(r!=null)return r
q=new A.r(null,null)
q.w=11
q.x=b
q.y=c
q.as=s
p=A.y(a,q)
a.eC.set(s,p)
return p},
b3(a,b,c,d){var t,s=b.as+("<"+A.a3(c)+">"),r=a.eC.get(s)
if(r!=null)return r
t=A.cw(a,b,c,s,d)
a.eC.set(s,t)
return t},
cw(a,b,c,d,e){var t,s,r,q,p,o,n,m
if(e){t=c.length
s=A.aQ(t)
for(r=0,q=0;q<t;++q){p=c[q]
if(p.w===1){s[q]=p;++r}}if(r>0){o=A.B(a,b,s,0)
n=A.G(a,c,s,0)
return A.b3(a,o,n,c!==n)}}m=new A.r(null,null)
m.w=12
m.x=b
m.y=c
m.as=d
return A.y(a,m)},
cm(a,b,c,d){return{u:a,e:b,r:c,s:[],p:0,n:d}},
cs(a){var t,s,r,q,p,o,n,m=a.r,l=a.s
for(t=m.length,s=0;s<t;){r=m.charCodeAt(s)
if(r>=48&&r<=57)s=A.co(s+1,r,m,l)
else if((((r|32)>>>0)-97&65535)<26||r===95||r===36||r===124)s=A.bv(a,s,m,l,!1)
else if(r===46)s=A.bv(a,s,m,l,!0)
else{++s
switch(r){case 44:break
case 58:l.push(!1)
break
case 33:l.push(!0)
break
case 59:l.push(A.A(a.u,a.e,l.pop()))
break
case 94:l.push(A.cy(a.u,l.pop()))
break
case 35:l.push(A.a5(a.u,5,"#"))
break
case 64:l.push(A.a5(a.u,2,"@"))
break
case 126:l.push(A.a5(a.u,3,"~"))
break
case 60:l.push(a.p)
a.p=l.length
break
case 62:A.cq(a,l)
break
case 38:A.cp(a,l)
break
case 63:q=a.u
l.push(A.bz(q,A.A(q,a.e,l.pop()),a.n))
break
case 47:q=a.u
l.push(A.by(q,A.A(q,a.e,l.pop()),a.n))
break
case 40:l.push(-3)
l.push(a.p)
a.p=l.length
break
case 41:A.cn(a,l)
break
case 91:l.push(a.p)
a.p=l.length
break
case 93:p=l.splice(a.p)
A.bw(a.u,a.e,p)
a.p=l.pop()
l.push(p)
l.push(-1)
break
case 123:l.push(a.p)
a.p=l.length
break
case 125:p=l.splice(a.p)
A.ct(a.u,a.e,p)
a.p=l.pop()
l.push(p)
l.push(-2)
break
case 43:o=m.indexOf("(",s)
l.push(m.substring(s,o))
l.push(-4)
l.push(a.p)
a.p=l.length
s=o+1
break
default:throw"Bad character "+r}}}n=l.pop()
return A.A(a.u,a.e,n)},
co(a,b,c,d){var t,s,r=b-48
for(t=c.length;a<t;++a){s=c.charCodeAt(a)
if(!(s>=48&&s<=57))break
r=r*10+(s-48)}d.push(r)
return a},
bv(a,b,c,d,e){var t,s,r,q,p,o,n=b+1
for(t=c.length;n<t;++n){s=c.charCodeAt(n)
if(s===46){if(e)break
e=!0}else{if(!((((s|32)>>>0)-97&65535)<26||s===95||s===36||s===124))r=s>=48&&s<=57
else r=!0
if(!r)break}}q=c.substring(b,n)
if(e){t=a.u
p=a.e
if(p.w===9)p=p.x
o=A.cD(t,p.x)[q]
if(o==null)A.bV('No "'+q+'" in "'+A.cf(p)+'"')
d.push(A.aP(t,p,o))}else d.push(q)
return n},
cq(a,b){var t,s=a.u,r=A.bu(a,b),q=b.pop()
if(typeof q=="string")b.push(A.a4(s,q,r))
else{t=A.A(s,a.e,q)
switch(t.w){case 11:b.push(A.b3(s,t,r,a.n))
break
default:b.push(A.b2(s,t,r))
break}}},
cn(a,b){var t,s,r,q=a.u,p=b.pop(),o=null,n=null
if(typeof p=="number")switch(p){case-1:o=b.pop()
break
case-2:n=b.pop()
break
default:b.push(p)
break}else b.push(p)
t=A.bu(a,b)
p=b.pop()
switch(p){case-3:p=b.pop()
if(o==null)o=q.sEA
if(n==null)n=q.sEA
s=A.A(q,a.e,p)
r=new A.at()
r.a=t
r.b=o
r.c=n
b.push(A.bx(q,s,r))
return
case-4:b.push(A.bA(q,b.pop(),t))
return
default:throw A.m(A.ab("Unexpected state under `()`: "+A.X(p)))}},
cp(a,b){var t=b.pop()
if(0===t){b.push(A.a5(a.u,1,"0&"))
return}if(1===t){b.push(A.a5(a.u,4,"1&"))
return}throw A.m(A.ab("Unexpected extended operation "+A.X(t)))},
bu(a,b){var t=b.splice(a.p)
A.bw(a.u,a.e,t)
a.p=b.pop()
return t},
A(a,b,c){if(typeof c=="string")return A.a4(a,c,a.sEA)
else if(typeof c=="number"){b.toString
return A.cr(a,b,c)}else return c},
bw(a,b,c){var t,s=c.length
for(t=0;t<s;++t)c[t]=A.A(a,b,c[t])},
ct(a,b,c){var t,s=c.length
for(t=2;t<s;t+=3)c[t]=A.A(a,b,c[t])},
cr(a,b,c){var t,s,r=b.w
if(r===9){if(c===0)return b.x
t=b.y
s=t.length
if(c<=s)return t[c-1]
c-=s
b=b.x
r=b.w}else if(c===0)return b
if(r!==8)throw A.m(A.ab("Indexed base must be an interface type"))
t=b.y
if(c<=t.length)return t[c-1]
throw A.m(A.ab("Bad index "+c+" for "+b.h(0)))},
dj(a,b,c){var t,s=b.d
if(s==null)s=b.d=new Map()
t=s.get(c)
if(t==null){t=A.i(a,b,null,c,null)
s.set(c,t)}return t},
i(a,b,c,d,e){var t,s,r,q,p,o,n,m,l,k,j
if(b===d)return!0
if(A.D(d))return!0
t=b.w
if(t===4)return!0
if(A.D(b))return!1
if(b.w===1)return!0
s=t===13
if(s)if(A.i(a,c[b.x],c,d,e))return!0
r=d.w
q=u.P
if(b===q||b===u.T){if(r===7)return A.i(a,b,c,d.x,e)
return d===q||d===u.T||r===6}if(d===u.K){if(t===7)return A.i(a,b.x,c,d,e)
return t!==6}if(t===7){if(!A.i(a,b.x,c,d,e))return!1
return A.i(a,A.b1(a,b),c,d,e)}if(t===6)return A.i(a,q,c,d,e)&&A.i(a,b.x,c,d,e)
if(r===7){if(A.i(a,b,c,d.x,e))return!0
return A.i(a,b,c,A.b1(a,d),e)}if(r===6)return A.i(a,b,c,q,e)||A.i(a,b,c,d.x,e)
if(s)return!1
q=t!==11
if((!q||t===12)&&d===u.Z)return!0
p=t===10
if(p&&d===u.L)return!0
if(r===12){if(b===u.g)return!0
if(t!==12)return!1
o=b.y
n=d.y
m=o.length
if(m!==n.length)return!1
c=c==null?o:o.concat(c)
e=e==null?n:n.concat(e)
for(l=0;l<m;++l){k=o[l]
j=n[l]
if(!A.i(a,k,c,j,e)||!A.i(a,j,e,k,c))return!1}return A.bK(a,b.x,c,d.x,e)}if(r===11){if(b===u.g)return!0
if(q)return!1
return A.bK(a,b,c,d,e)}if(t===8){if(r!==8)return!1
return A.cU(a,b,c,d,e)}if(p&&r===10)return A.cZ(a,b,c,d,e)
return!1},
bK(a2,a3,a4,a5,a6){var t,s,r,q,p,o,n,m,l,k,j,i,h,g,f,e,d,c,b,a,a0,a1
if(!A.i(a2,a3.x,a4,a5.x,a6))return!1
t=a3.y
s=a5.y
r=t.a
q=s.a
p=r.length
o=q.length
if(p>o)return!1
n=o-p
m=t.b
l=s.b
k=m.length
j=l.length
if(p+k<o+j)return!1
for(i=0;i<p;++i){h=r[i]
if(!A.i(a2,q[i],a6,h,a4))return!1}for(i=0;i<n;++i){h=m[i]
if(!A.i(a2,q[p+i],a6,h,a4))return!1}for(i=0;i<j;++i){h=m[n+i]
if(!A.i(a2,l[i],a6,h,a4))return!1}g=t.c
f=s.c
e=g.length
d=f.length
for(c=0,b=0;b<d;b+=3){a=f[b]
for(;;){if(c>=e)return!1
a0=g[c]
c+=3
if(a<a0)return!1
a1=g[c-2]
if(a0<a){if(a1)return!1
continue}h=f[b+1]
if(a1&&!h)return!1
h=g[c-1]
if(!A.i(a2,f[b+2],a6,h,a4))return!1
break}}while(c<e){if(g[c+1])return!1
c+=3}return!0},
cU(a,b,c,d,e){var t,s,r,q,p,o=b.x,n=d.x
while(o!==n){t=a.tR[o]
if(t==null)return!1
if(typeof t=="string"){o=t
continue}s=t[n]
if(s==null)return!1
r=s.length
q=r>0?new Array(r):v.typeUniverse.sEA
for(p=0;p<r;++p)q[p]=A.aP(a,b,s[p])
return A.bD(a,q,null,c,d.y,e)}return A.bD(a,b.y,null,c,d.y,e)},
bD(a,b,c,d,e,f){var t,s=b.length
for(t=0;t<s;++t)if(!A.i(a,b[t],d,e[t],f))return!1
return!0},
cZ(a,b,c,d,e){var t,s=b.y,r=d.y,q=s.length
if(q!==r.length)return!1
if(b.x!==d.x)return!1
for(t=0;t<q;++t)if(!A.i(a,s[t],c,r[t],e))return!1
return!0},
I(a){var t=a.w,s=!0
if(!(a===u.P||a===u.T))if(!A.D(a))if(t!==6)s=t===7&&A.I(a.x)
return s},
D(a){var t=a.w
return t===2||t===3||t===4||t===5||a===u.X},
bC(a,b){var t,s,r=Object.keys(b),q=r.length
for(t=0;t<q;++t){s=r[t]
a[s]=b[s]}},
aQ(a){return a>0?new Array(a):v.typeUniverse.sEA},
r:function r(a,b){var _=this
_.a=a
_.b=b
_.r=_.f=_.d=_.c=null
_.w=0
_.as=_.Q=_.z=_.y=_.x=null},
at:function at(){this.c=this.b=this.a=null},
aN:function aN(a){this.a=a},
aL:function aL(){},
au:function au(a){this.a=a},
e:function e(){},
cg(a,b,c){var t=J.c0(b)
if(!t.m())return a
if(c.length===0){do a+=A.X(t.gl())
while(t.m())}else{a+=A.X(t.gl())
while(t.m())a=a+c+A.X(t.gl())}return a},
aA(a){if(typeof a=="number"||A.b8(a)||a==null)return J.a9(a)
if(typeof a=="string")return JSON.stringify(a)
return A.ce(a)},
ab(a){return new A.aw(a)},
cl(a){return new A.as(a)},
bs(a){return new A.aK(a)},
bm(a){return new A.ay(a)},
bq(a,b,c){var t,s
if(A.dk(a))return b+"..."+c
t=new A.aH(b)
B.f.u($.a6,a)
try{s=t
s.a=A.cg(s.a,a,", ")}finally{if(0>=$.a6.length)return A.be($.a6,-1)
$.a6.pop()}t.a+=c
s=t.a
return s.charCodeAt(0)==0?s:s},
u(a){A.dp(a)},
az:function az(){},
aw:function aw(a){this.a=a},
aJ:function aJ(){},
J:function J(a,b,c,d){var _=this
_.a=a
_.b=b
_.c=c
_.d=d},
aE:function aE(a,b,c,d){var _=this
_.a=a
_.b=b
_.c=c
_.d=d},
aB:function aB(a,b,c,d,e){var _=this
_.f=a
_.a=b
_.b=c
_.c=d
_.d=e},
as:function as(a){this.a=a},
aK:function aK(a){this.a=a},
ay:function ay(a){this.a=a},
W:function W(){},
j:function j(){},
aH:function aH(a){this.a=a},
bW(a){return v.mangledGlobalNames[a]},
dp(a){if(typeof dartPrint=="function"){dartPrint(a)
return}if(typeof console=="object"&&typeof console.log!="undefined"){console.log(a)
return}if(typeof print=="function"){print(a)
return}throw"Unable to print message: "+String(a)},
dr(a){throw A.k(new A.aD("Field '"+a+"' has been assigned during initialization."),new Error())},
b9(a,b,c,d){return d.a(a[b].apply(a,c))},
dm(){var t,s,r,q,p,o,n,m,l
A.u("dartgfx: starting")
t=v.G
s=B.a.k(A.b9(t.gemini,"winCreate",[320,260,320,210,"Dart GFX"],u.i))
if(s===0){A.u("dartgfx: window create failed")
return}A.u("dartgfx: window created")
A.bo(s,0,0,320,210,255)
A.bo(s,20,20,130,65,16776960)
A.u("dartgfx: rects drawn")
for(r=0;r<110;++r)t.gemini.setPixel(s,170+r,20+r,16777215)
A.u("dartgfx: pixels drawn")
A.bp(s,24,30,"Dart!",16711680)
A.bp(s,24,105,"press any key",16777215)
A.u("dartgfx: text drawn")
t.gemini.beep(880)
t.gemini.sleepMs(200)
t.gemini.beep(0)
A.u("dartgfx: beep done")
q=B.b.h(B.a.k(A.av(t.gemini.ticks())))
p=A.bE(t.gemini.writeFile("/APPDATA/DARTTEST.TXT","dart wrote this at tick "+q))
o=A.b6(t.gemini.readFile("/APPDATA/DARTTEST.TXT"))
if(o==null)o=null
q=B.p.h(p)
n=o==null?"null":B.b.h(o.length)
A.u("dartgfx: file write="+q+" read="+n)
m=B.a.k(A.av(t.gemini.ticks()))
l=0
for(;;){if(!(l===0&&B.a.k(A.av(t.gemini.ticks()))-m<2000))break
l=B.a.k(A.av(t.gemini.pollKey(s)))
t.gemini.sleepMs(50)}A.u("dartgfx: key "+B.b.h(l))
A.u("dartgfx: done")},
bo(a,b,c,d,e,f){return A.b9(v.G.gemini,"fillRect",[a,b,c,d,e,f],u.X)},
bp(a,b,c,d,e){return A.b9(v.G.gemini,"drawString",[a,b,c,d,e],u.X)}},B={}
var w=[A,J,B]
var $={}
A.b0.prototype={}
J.ad.prototype={
h(a){return"Instance of '"+A.ar(a)+"'"},
gi(a){return A.C(A.b7(this))}}
J.K.prototype={
h(a){return String(a)},
gi(a){return A.C(u.y)},
$ib:1,
$iaT:1}
J.M.prototype={
h(a){return"null"},
$ib:1}
J.Q.prototype={$ih:1}
J.w.prototype={
h(a){return String(a)}}
J.aq.prototype={}
J.Z.prototype={}
J.v.prototype={
h(a){var t=a[$.bZ()]
if(t==null)t=a[$.bY()]
if(t==null)return this.A(a)
return"JavaScript function for "+J.a9(t)}}
J.P.prototype={
h(a){return String(a)}}
J.R.prototype={
h(a){return String(a)}}
J.n.prototype={
u(a,b){A.aR(a).c.a(b)
a.$flags&1&&A.ds(a,29)
a.push(b)},
h(a){return A.bq(a,"[","]")},
gv(a){return new J.aa(a,a.length,A.aR(a).t("aa<1>"))},
gj(a){return a.length},
$if:1,
$ic:1}
J.ae.prototype={
B(a){var t,s,r
if(!Array.isArray(a))return null
t=a.$flags|0
if((t&4)!==0)s="const, "
else if((t&2)!==0)s="unmodifiable, "
else s=(t&1)!==0?"fixed, ":""
r="Instance of '"+A.ar(a)+"'"
if(s==="")return r
return r+" ("+s+"length: "+a.length+")"}}
J.aC.prototype={}
J.aa.prototype={
gl(){var t=this.d
return t==null?this.$ti.c.a(t):t},
m(){var t,s=this,r=s.a,q=r.length
if(s.b!==q){r=A.dq(r)
throw A.m(r)}t=s.c
if(t>=q){s.d=null
return!1}s.d=r[t]
s.c=t+1
return!0}}
J.N.prototype={
k(a){if(a>0){if(a!==1/0)return Math.round(a)}else if(a>-1/0)return 0-Math.round(0-a)
throw A.m(A.cl(""+a+".round()"))},
h(a){if(a===0&&1/a<0)return"-0.0"
else return""+a},
gi(a){return A.C(u.H)},
$id:1}
J.L.prototype={
gi(a){return A.C(u.S)},
$ib:1,
$ia:1}
J.af.prototype={
gi(a){return A.C(u.i)},
$ib:1}
J.O.prototype={
h(a){return a},
gi(a){return A.C(u.N)},
gj(a){return a.length},
$ib:1,
$ix:1}
A.aD.prototype={
h(a){return"LateInitializationError: "+this.a}}
A.ag.prototype={
gl(){var t=this.d
return t==null?this.$ti.c.a(t):t},
m(){var t,s=this,r=s.a,q=r.length
if(s.b!==q)throw A.m(A.bm(r))
t=s.c
if(t>=q){s.d=null
return!1}s.d=r[t]
s.c=t+1
return!0}}
A.l.prototype={}
A.Y.prototype={}
A.z.prototype={
h(a){var t=this.constructor,s=t==null?null:t.name
return"Closure '"+A.bX(s==null?"unknown":s)+"'"},
gC(){return this},
$C:"$1",
$R:1,
$D:null}
A.ax.prototype={$C:"$2",$R:2}
A.aI.prototype={}
A.aG.prototype={
h(a){var t=this.$static_name
if(t==null)return"Closure of unknown static method"
return"Closure '"+A.bX(t)+"'"}}
A.ac.prototype={
h(a){return"Closure '"+this.$_name+"' of "+("Instance of '"+A.ar(this.a)+"'")}}
A.aF.prototype={
h(a){return"RuntimeError: "+this.a}}
A.aW.prototype={
$1(a){return this.a(a)},
$S:0}
A.aX.prototype={
$2(a,b){return this.a(a,b)},
$S:1}
A.aY.prototype={
$1(a){return this.a(A.b5(a))},
$S:2}
A.E.prototype={
gi(a){return B.t},
$ib:1}
A.U.prototype={}
A.ah.prototype={
gi(a){return B.u},
$ib:1}
A.F.prototype={
gj(a){return a.length},
$io:1}
A.S.prototype={$if:1,$ic:1}
A.T.prototype={$if:1,$ic:1}
A.ai.prototype={
gi(a){return B.v},
$ib:1}
A.aj.prototype={
gi(a){return B.w},
$ib:1}
A.ak.prototype={
gi(a){return B.x},
$ib:1}
A.al.prototype={
gi(a){return B.y},
$ib:1}
A.am.prototype={
gi(a){return B.z},
$ib:1}
A.an.prototype={
gi(a){return B.A},
$ib:1}
A.ao.prototype={
gi(a){return B.B},
$ib:1}
A.V.prototype={
gi(a){return B.C},
gj(a){return a.length},
$ib:1}
A.ap.prototype={
gi(a){return B.D},
gj(a){return a.length},
$ib:1}
A.a_.prototype={}
A.a0.prototype={}
A.a1.prototype={}
A.a2.prototype={}
A.r.prototype={
t(a){return A.aP(v.typeUniverse,this,a)},
D(a){return A.cB(v.typeUniverse,this,a)}}
A.at.prototype={}
A.aN.prototype={
h(a){return A.p(this.a,null)}}
A.aL.prototype={
h(a){return this.a}}
A.au.prototype={}
A.e.prototype={
gv(a){return new A.ag(a,a.length,A.a8(a).t("ag<e.E>"))},
h(a){return A.bq(a,"[","]")}}
A.az.prototype={}
A.aw.prototype={
h(a){var t=this.a
if(t!=null)return"Assertion failed: "+A.aA(t)
return"Assertion failed"}}
A.aJ.prototype={}
A.J.prototype={
gp(){return"Invalid argument"+(!this.a?"(s)":"")},
gn(){return""},
h(a){var t=this,s=t.c,r=s==null?"":" ("+s+")",q=t.d,p=q==null?"":": "+q,o=t.gp()+r+p
if(!t.a)return o
return o+t.gn()+": "+A.aA(t.gq())},
gq(){return this.b}}
A.aE.prototype={
gq(){return A.bF(this.b)},
gp(){return"RangeError"},
gn(){return""}}
A.aB.prototype={
gq(){return A.b4(this.b)},
gp(){return"RangeError"},
gn(){if(A.b4(this.b)<0)return": index must not be negative"
var t=this.f
if(t===0)return": no indices are valid"
return": index should be less than "+t},
gj(a){return this.f}}
A.as.prototype={
h(a){return"Unsupported operation: "+this.a}}
A.aK.prototype={
h(a){return"UnimplementedError: "+this.a}}
A.ay.prototype={
h(a){return"Concurrent modification during iteration: "+A.aA(this.a)+"."}}
A.W.prototype={
h(a){return"null"}}
A.j.prototype={$ij:1,
h(a){return"Instance of '"+A.ar(this)+"'"},
gi(a){return A.dd(this)},
toString(){return this.h(this)}}
A.aH.prototype={
gj(a){return this.a.length},
h(a){var t=this.a
return t.charCodeAt(0)==0?t:t}};(function aliases(){var t=J.w.prototype
t.A=t.h})();(function inheritance(){var t=hunkHelpers.mixin,s=hunkHelpers.inherit,r=hunkHelpers.inheritMany
s(A.j,null)
r(A.j,[A.b0,J.ad,A.Y,J.aa,A.az,A.ag,A.l,A.z,A.r,A.at,A.aN,A.e,A.W,A.aH])
r(J.ad,[J.K,J.M,J.Q,J.P,J.R,J.N,J.O])
r(J.Q,[J.w,J.n,A.E,A.U])
r(J.w,[J.aq,J.Z,J.v])
s(J.ae,A.Y)
s(J.aC,J.n)
r(J.N,[J.L,J.af])
r(A.az,[A.aD,A.aF,A.aL,A.aw,A.aJ,A.J,A.as,A.aK,A.ay])
r(A.z,[A.ax,A.aI,A.aW,A.aY])
r(A.aI,[A.aG,A.ac])
s(A.aX,A.ax)
r(A.U,[A.ah,A.F])
r(A.F,[A.a_,A.a1])
s(A.a0,A.a_)
s(A.S,A.a0)
s(A.a2,A.a1)
s(A.T,A.a2)
r(A.S,[A.ai,A.aj])
r(A.T,[A.ak,A.al,A.am,A.an,A.ao,A.V,A.ap])
s(A.au,A.aL)
r(A.J,[A.aE,A.aB])
t(A.a_,A.e)
t(A.a0,A.l)
t(A.a1,A.e)
t(A.a2,A.l)})()
var v={G:typeof self!="undefined"?self:globalThis,typeUniverse:{eC:new Map(),tR:{},eT:{},tPV:{},sEA:[]},mangledGlobalNames:{a:"int",d:"double",bS:"num",x:"String",aT:"bool",W:"Null",c:"List",j:"Object",dz:"Map",h:"JSObject"},mangledNames:{},types:["@(@)","@(@,x)","@(x)"],interceptorsByTag:null,leafTags:null,arrayRti:Symbol("$ti")}
A.cA(v.typeUniverse,JSON.parse('{"aq":"w","Z":"w","v":"w","dA":"E","K":{"aT":[],"b":[]},"M":{"b":[]},"Q":{"h":[]},"w":{"h":[]},"n":{"c":["1"],"h":[],"f":["1"]},"ae":{"Y":[]},"aC":{"n":["1"],"c":["1"],"h":[],"f":["1"]},"N":{"d":[]},"L":{"d":[],"a":[],"b":[]},"af":{"d":[],"b":[]},"O":{"x":[],"b":[]},"E":{"h":[],"b":[]},"U":{"h":[]},"ah":{"h":[],"b":[]},"F":{"o":["1"],"h":[]},"S":{"e":["d"],"c":["d"],"o":["d"],"h":[],"f":["d"],"l":["d"]},"T":{"e":["a"],"c":["a"],"o":["a"],"h":[],"f":["a"],"l":["a"]},"ai":{"e":["d"],"c":["d"],"o":["d"],"h":[],"f":["d"],"l":["d"],"b":[],"e.E":"d"},"aj":{"e":["d"],"c":["d"],"o":["d"],"h":[],"f":["d"],"l":["d"],"b":[],"e.E":"d"},"ak":{"e":["a"],"c":["a"],"o":["a"],"h":[],"f":["a"],"l":["a"],"b":[],"e.E":"a"},"al":{"e":["a"],"c":["a"],"o":["a"],"h":[],"f":["a"],"l":["a"],"b":[],"e.E":"a"},"am":{"e":["a"],"c":["a"],"o":["a"],"h":[],"f":["a"],"l":["a"],"b":[],"e.E":"a"},"an":{"e":["a"],"c":["a"],"o":["a"],"h":[],"f":["a"],"l":["a"],"b":[],"e.E":"a"},"ao":{"e":["a"],"c":["a"],"o":["a"],"h":[],"f":["a"],"l":["a"],"b":[],"e.E":"a"},"V":{"e":["a"],"c":["a"],"o":["a"],"h":[],"f":["a"],"l":["a"],"b":[],"e.E":"a"},"ap":{"e":["a"],"c":["a"],"o":["a"],"h":[],"f":["a"],"l":["a"],"b":[],"e.E":"a"},"cd":{"c":["a"],"f":["a"]},"ck":{"c":["a"],"f":["a"]},"cj":{"c":["a"],"f":["a"]},"cb":{"c":["a"],"f":["a"]},"ch":{"c":["a"],"f":["a"]},"cc":{"c":["a"],"f":["a"]},"ci":{"c":["a"],"f":["a"]},"c9":{"c":["d"],"f":["d"]},"ca":{"c":["d"],"f":["d"]}}'))
A.cz(v.typeUniverse,JSON.parse('{"F":1}'))
var u=(function rtii(){var t=A.bb
return{Z:t("dy"),s:t("n<x>"),b:t("n<@>"),T:t("M"),m:t("h"),g:t("v"),p:t("o<@>"),j:t("c<@>"),P:t("W"),K:t("j"),L:t("dB"),N:t("x"),R:t("b"),o:t("Z"),y:t("aT"),i:t("d"),S:t("a"),O:t("bn<W>?"),z:t("h?"),X:t("j?"),v:t("x?"),u:t("aT?"),I:t("d?"),t:t("a?"),n:t("bS?"),H:t("bS")}})();(function constants(){B.o=J.ad.prototype
B.f=J.n.prototype
B.p=J.K.prototype
B.b=J.L.prototype
B.a=J.N.prototype
B.q=J.v.prototype
B.r=J.Q.prototype
B.h=J.aq.prototype
B.c=J.Z.prototype
B.d=function getTagFallback(o) {
  var s = Object.prototype.toString.call(o);
  return s.substring(8, s.length - 1);
}
B.i=function() {
  var toStringFunction = Object.prototype.toString;
  function getTag(o) {
    var s = toStringFunction.call(o);
    return s.substring(8, s.length - 1);
  }
  function getUnknownTag(object, tag) {
    if (/^HTML[A-Z].*Element$/.test(tag)) {
      var name = toStringFunction.call(object);
      if (name == "[object Object]") return null;
      return "HTMLElement";
    }
  }
  function getUnknownTagGenericBrowser(object, tag) {
    if (object instanceof HTMLElement) return "HTMLElement";
    return getUnknownTag(object, tag);
  }
  function prototypeForTag(tag) {
    if (typeof window == "undefined") return null;
    if (typeof window[tag] == "undefined") return null;
    var constructor = window[tag];
    if (typeof constructor != "function") return null;
    return constructor.prototype;
  }
  function discriminator(tag) { return null; }
  var isBrowser = typeof HTMLElement == "function";
  return {
    getTag: getTag,
    getUnknownTag: isBrowser ? getUnknownTagGenericBrowser : getUnknownTag,
    prototypeForTag: prototypeForTag,
    discriminator: discriminator };
}
B.n=function(getTagFallback) {
  return function(hooks) {
    if (typeof navigator != "object") return hooks;
    var userAgent = navigator.userAgent;
    if (typeof userAgent != "string") return hooks;
    if (userAgent.indexOf("DumpRenderTree") >= 0) return hooks;
    if (userAgent.indexOf("Chrome") >= 0) {
      function confirm(p) {
        return typeof window == "object" && window[p] && window[p].name == p;
      }
      if (confirm("Window") && confirm("HTMLElement")) return hooks;
    }
    hooks.getTag = getTagFallback;
  };
}
B.j=function(hooks) {
  if (typeof dartExperimentalFixupGetTag != "function") return hooks;
  hooks.getTag = dartExperimentalFixupGetTag(hooks.getTag);
}
B.m=function(hooks) {
  if (typeof navigator != "object") return hooks;
  var userAgent = navigator.userAgent;
  if (typeof userAgent != "string") return hooks;
  if (userAgent.indexOf("Firefox") == -1) return hooks;
  var getTag = hooks.getTag;
  var quickMap = {
    "BeforeUnloadEvent": "Event",
    "DataTransfer": "Clipboard",
    "GeoGeolocation": "Geolocation",
    "Location": "!Location",
    "WorkerMessageEvent": "MessageEvent",
    "XMLDocument": "!Document"};
  function getTagFirefox(o) {
    var tag = getTag(o);
    return quickMap[tag] || tag;
  }
  hooks.getTag = getTagFirefox;
}
B.l=function(hooks) {
  if (typeof navigator != "object") return hooks;
  var userAgent = navigator.userAgent;
  if (typeof userAgent != "string") return hooks;
  if (userAgent.indexOf("Trident/") == -1) return hooks;
  var getTag = hooks.getTag;
  var quickMap = {
    "BeforeUnloadEvent": "Event",
    "DataTransfer": "Clipboard",
    "HTMLDDElement": "HTMLElement",
    "HTMLDTElement": "HTMLElement",
    "HTMLPhraseElement": "HTMLElement",
    "Position": "Geoposition"
  };
  function getTagIE(o) {
    var tag = getTag(o);
    var newTag = quickMap[tag];
    if (newTag) return newTag;
    if (tag == "Object") {
      if (window.DataView && (o instanceof window.DataView)) return "DataView";
    }
    return tag;
  }
  function prototypeForTagIE(tag) {
    var constructor = window[tag];
    if (constructor == null) return null;
    return constructor.prototype;
  }
  hooks.getTag = getTagIE;
  hooks.prototypeForTag = prototypeForTagIE;
}
B.k=function(hooks) {
  var getTag = hooks.getTag;
  var prototypeForTag = hooks.prototypeForTag;
  function getTagFixed(o) {
    var tag = getTag(o);
    if (tag == "Document") {
      if (!!o.xmlVersion) return "!Document";
      return "!HTMLDocument";
    }
    return tag;
  }
  function prototypeForTagFixed(tag) {
    if (tag == "Document") return null;
    return prototypeForTag(tag);
  }
  hooks.getTag = getTagFixed;
  hooks.prototypeForTag = prototypeForTagFixed;
}
B.e=function(hooks) { return hooks; }

B.t=A.t("du")
B.u=A.t("dv")
B.v=A.t("c9")
B.w=A.t("ca")
B.x=A.t("cb")
B.y=A.t("cc")
B.z=A.t("cd")
B.A=A.t("ch")
B.B=A.t("ci")
B.C=A.t("cj")
B.D=A.t("ck")})();(function staticFields(){$.aM=null
$.a6=A.aS([],A.bb("n<j>"))
$.bj=null
$.bi=null
$.bR=null
$.bP=null
$.bU=null
$.aU=null
$.aZ=null
$.bd=null})();(function lazyInitializers(){var t=hunkHelpers.lazyFinal
t($,"dx","bZ",()=>A.aV("_$dart_dartClosure"))
t($,"dw","bY",()=>A.aV("_$dart_dartClosure_dartJSInterop"))
t($,"dC","c_",()=>A.aS([new J.ae()],A.bb("n<Y>")))})();(function nativeSupport(){!function(){var t=function(a){var n={}
n[a]=1
return Object.keys(hunkHelpers.convertToFastObject(n))[0]}
v.getIsolateTag=function(a){return t("___dart_"+a+v.isolateTag)}
var s="___dart_isolate_tags_"
var r=Object[s]||(Object[s]=Object.create(null))
var q="_ZxYxX"
for(var p=0;;p++){var o=t(q+"_"+p+"_")
if(!(o in r)){r[o]=1
v.isolateTag=o
break}}v.dispatchPropertyName=v.getIsolateTag("dispatch_record")}()
hunkHelpers.setOrUpdateInterceptorsByTag({ArrayBuffer:A.E,SharedArrayBuffer:A.E,ArrayBufferView:A.U,DataView:A.ah,Float32Array:A.ai,Float64Array:A.aj,Int16Array:A.ak,Int32Array:A.al,Int8Array:A.am,Uint16Array:A.an,Uint32Array:A.ao,Uint8ClampedArray:A.V,CanvasPixelArray:A.V,Uint8Array:A.ap})
hunkHelpers.setOrUpdateLeafTags({ArrayBuffer:true,SharedArrayBuffer:true,ArrayBufferView:false,DataView:true,Float32Array:true,Float64Array:true,Int16Array:true,Int32Array:true,Int8Array:true,Uint16Array:true,Uint32Array:true,Uint8ClampedArray:true,CanvasPixelArray:true,Uint8Array:false})
A.F.$nativeSuperclassTag="ArrayBufferView"
A.a_.$nativeSuperclassTag="ArrayBufferView"
A.a0.$nativeSuperclassTag="ArrayBufferView"
A.S.$nativeSuperclassTag="ArrayBufferView"
A.a1.$nativeSuperclassTag="ArrayBufferView"
A.a2.$nativeSuperclassTag="ArrayBufferView"
A.T.$nativeSuperclassTag="ArrayBufferView"})()
Function.prototype.$0=function(){return this()}
Function.prototype.$1=function(a){return this(a)}
Function.prototype.$2=function(a,b){return this(a,b)}
convertAllToFastObject(w)
convertToFastObject($);(function(a){if(typeof document==="undefined"){a(null)
return}if(typeof document.currentScript!="undefined"){a(document.currentScript)
return}var t=document.scripts
function onLoad(b){for(var r=0;r<t.length;++r){t[r].removeEventListener("load",onLoad,false)}a(b.target)}for(var s=0;s<t.length;++s){t[s].addEventListener("load",onLoad,false)}})(function(a){v.currentScript=a
var t=A.dm
if(typeof dartMainRunner==="function"){dartMainRunner(t,[])}else{t([])}})})()