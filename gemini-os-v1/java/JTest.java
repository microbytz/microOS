import uj.lang.RT;

public class JTest implements Runnable{

	private static int counter = 0;

	private static void print(String s){

		int i, L = s.Xlen_();
		for(i = 0; i < L; i++) RT.consolePut((char)s.XbyteAt_(i));
	}

	private static void println(String s){ print(s); RT.consolePut('\n'); }

	private static String itoa(int v){

		byte[] buf = new byte[12];
		int i = buf.length;
		boolean neg = v < 0;
		if(neg) v = -v;
		do{ buf[--i] = (byte)('0' + v % 10); v /= 10; }while(v != 0);
		if(neg) buf[--i] = (byte)'-';
		byte[] s = new byte[buf.length - i];
		int j = 0;
		while(i < buf.length) s[j++] = buf[i++];
		return new String(s);
	}

	static class Animal{

		String name;
		Animal(String n){ name = n; }
		String speak(){ return "..."; }
	}

	static class Dog extends Animal{

		Dog(String n){ super(n); }
		String speak(){ return "woof"; }
	}

	static class Cat extends Animal{

		Cat(String n){ super(n); }
		String speak(){ return "meow"; }
	}

	public void run(){					// green thread: interleaved counter

		while(counter < 5){
			counter++;
			RT.consolePut('>');
		}
	}

	public static void main(){

		println("JAVA: uJ VM on Gemini OS");

		//polymorphism
		Animal[] zoo = new Animal[2];
		zoo[0] = new Dog("rex");
		zoo[1] = new Cat("tom");
		println("JAVA: dog says " + zoo[0].speak() + ", cat says " + zoo[1].speak());

		//exceptions: real throw/catch (VM-level faults like OOB are
		//engine errors in uJ, not Throwable objects)
		try{
			throw new Exception();
		}
		catch(Exception e){
			println("JAVA: caught thrown exception ok");
		}
		int[] arr = new int[3];
		arr[2] = 42;
		println("JAVA: array ok " + itoa(arr[2]));

		//string + int
		int sum = 0;
		for(int i = 1; i <= 10; i++) sum += i;
		println("JAVA: sum 1..10 = " + itoa(sum));

		//green thread
		RT.threadCreate(new JTest());
		while(counter < 5) RT.consolePut('.');
		println("");
		println("JAVA: thread counted to " + itoa(counter));

		//GC pressure
		Object o = null;
		for(int i = 0; i < 200; i++) o = "x" + itoa(i);
		println("JAVA: gc loop ok");
		println("JAVA: done");
	}
}
